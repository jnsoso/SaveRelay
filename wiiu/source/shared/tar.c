#include "tar.h"

#include <dirent.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static char g_err[256];

static void set_err(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g_err, sizeof(g_err), fmt, ap);
    va_end(ap);
}

const char *tar_error(void) { return g_err; }

void buf_free(Buffer *b) {
    free(b->data);
    b->data = NULL;
    b->len = b->cap = 0;
}

static int buf_reserve(Buffer *b, size_t extra) {
    if (b->len + extra <= b->cap) return 0;
    size_t ncap = b->cap ? b->cap : 64 * 1024;
    while (ncap < b->len + extra) ncap *= 2;
    uint8_t *n = realloc(b->data, ncap);
    if (!n) { set_err("out of memory"); return -1; }
    b->data = n;
    b->cap = ncap;
    return 0;
}

static int buf_append(Buffer *b, const void *src, size_t n) {
    if (buf_reserve(b, n)) return -1;
    if (src) memcpy(b->data + b->len, src, n);
    else memset(b->data + b->len, 0, n);
    b->len += n;
    return 0;
}

int mkdirs(const char *path) {
    char tmp[512];
    snprintf(tmp, sizeof(tmp), "%s", path);
    size_t len = strlen(tmp);
    if (len && tmp[len - 1] == '/') tmp[len - 1] = 0;
    // Skip a device prefix like "storage_mlc01:/" or "fs:/"
    char *start = strchr(tmp, ':');
    start = start ? start + 2 : tmp + 1;
    for (char *p = start; *p; p++) {
        if (*p == '/') {
            *p = 0;
            mkdir(tmp, 0777);
            *p = '/';
        }
    }
    if (mkdir(tmp, 0777) != 0 && errno != EEXIST) {
        struct stat st;
        if (stat(tmp, &st) != 0 || !S_ISDIR(st.st_mode)) return -1;
    }
    return 0;
}

// ---------------------------------------------------------------- writing

static void octal(char *dst, size_t width, unsigned long long v) {
    // width includes the terminating NUL
    snprintf(dst, width, "%0*llo", (int)(width - 1), v);
}

static int write_header(Buffer *out, const char *rel, size_t size, char type) {
    uint8_t h[512];
    memset(h, 0, sizeof(h));
    size_t rl = strlen(rel);
    if (rl < 100) {
        memcpy(h, rel, rl);
    } else {
        // split into prefix (155) / name (100) at a '/'
        const char *split = NULL;
        for (const char *p = rel; *p; p++)
            if (*p == '/' && (size_t)(p - rel) <= 155 && strlen(p + 1) < 100) { split = p; break; }
        if (!split) { set_err("path too long: %s", rel); return -1; }
        memcpy(h + 345, rel, split - rel);
        memcpy(h, split + 1, strlen(split + 1));
    }
    octal((char *)h + 100, 8, type == '5' ? 0755 : 0644);
    octal((char *)h + 108, 8, 0);
    octal((char *)h + 116, 8, 0);
    octal((char *)h + 124, 12, size);
    octal((char *)h + 136, 12, 0);
    h[156] = type;
    memcpy(h + 257, "ustar", 6);
    memcpy(h + 263, "00", 2);
    memset(h + 148, ' ', 8);
    unsigned sum = 0;
    for (int i = 0; i < 512; i++) sum += h[i];
    snprintf((char *)h + 148, 8, "%06o", sum);
    h[155] = ' ';
    return buf_append(out, h, 512);
}

static int pack_rec(const char *root, const char *rel, Buffer *out, int *count) {
    char full[512];
    if (rel[0]) snprintf(full, sizeof(full), "%s/%s", root, rel);
    else snprintf(full, sizeof(full), "%s", root);

    DIR *d = opendir(full);
    if (!d) { set_err("can't open %s", full); return -1; }
    struct dirent *e;
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        char crel[512], cfull[512];
        if (rel[0]) snprintf(crel, sizeof(crel), "%s/%s", rel, e->d_name);
        else snprintf(crel, sizeof(crel), "%s", e->d_name);
        snprintf(cfull, sizeof(cfull), "%s/%s", root, crel);

        struct stat st;
        if (stat(cfull, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            char dname[516];
            snprintf(dname, sizeof(dname), "%s/", crel);
            if (write_header(out, dname, 0, '5') || pack_rec(root, crel, out, count)) {
                closedir(d);
                return -1;
            }
        } else {
            FILE *f = fopen(cfull, "rb");
            if (!f) { set_err("can't read %s", cfull); closedir(d); return -1; }
            fseek(f, 0, SEEK_END);
            long sz = ftell(f);
            fseek(f, 0, SEEK_SET);
            if (sz < 0 || write_header(out, crel, (size_t)sz, '0')) { fclose(f); closedir(d); return -1; }
            size_t padded = ((size_t)sz + 511) & ~(size_t)511;
            if (buf_reserve(out, padded)) { fclose(f); closedir(d); return -1; }
            size_t got = fread(out->data + out->len, 1, (size_t)sz, f);
            fclose(f);
            if (got != (size_t)sz) { set_err("short read %s", cfull); closedir(d); return -1; }
            memset(out->data + out->len + sz, 0, padded - sz);
            out->len += padded;
            (*count)++;
        }
    }
    closedir(d);
    return 0;
}

int tar_pack_dir(const char *root, Buffer *out) {
    int count = 0;
    if (pack_rec(root, "", out, &count)) return -1;
    if (buf_append(out, NULL, 1024)) return -1;   // two zero blocks = end of archive
    return count;
}

// ---------------------------------------------------------------- reading

static unsigned long long parse_octal(const uint8_t *p, size_t n) {
    unsigned long long v = 0;
    for (size_t i = 0; i < n && p[i]; i++) {
        if (p[i] == ' ') continue;
        if (p[i] < '0' || p[i] > '7') break;
        v = v * 8 + (p[i] - '0');
    }
    return v;
}

static int safe_path(const char *p) {
    if (!p[0] || p[0] == '/' || strchr(p, ':') || strchr(p, '\\')) return 0;
    const char *s = p;
    while (*s) {
        if (s[0] == '.' && s[1] == '.' && (s[2] == '/' || s[2] == 0)) return 0;
        const char *n = strchr(s, '/');
        if (!n) break;
        s = n + 1;
    }
    return 1;
}

static int walk(const uint8_t *data, size_t len, tar_entry_cb cb, void *ctx) {
    size_t off = 0;
    while (off + 512 <= len) {
        const uint8_t *h = data + off;
        int zero = 1;
        for (int i = 0; i < 512; i++) if (h[i]) { zero = 0; break; }
        if (zero) return 0;

        char name[256];
        char prefix[156] = {0}, base[101] = {0};
        memcpy(base, h, 100);
        if (!memcmp(h + 257, "ustar", 5)) memcpy(prefix, h + 345, 155);
        if (prefix[0]) snprintf(name, sizeof(name), "%s/%s", prefix, base);
        else snprintf(name, sizeof(name), "%s", base);

        size_t size = (size_t)parse_octal(h + 124, 12);
        char type = h[156] ? (char)h[156] : '0';
        off += 512;
        if (off + size > len) { set_err("tar truncated"); return -1; }
        int r = cb(name, type, data + off, size, ctx);
        if (r) return r;
        off += (size + 511) & ~(size_t)511;
    }
    return 0;
}

typedef struct {
    const char *root;
    tar_path_filter filter;
    void *fctx;
    int count;
} UnpackCtx;

static int unpack_cb(const char *path, char type, const uint8_t *data, size_t size, void *vctx) {
    UnpackCtx *c = vctx;
    char rel[256];
    snprintf(rel, sizeof(rel), "%s", path);
    size_t rl = strlen(rel);
    while (rl && rel[rl - 1] == '/') rel[--rl] = 0;
    if (!rl) return 0;
    if (!safe_path(rel)) { set_err("unsafe path in tar: %s", path); return -1; }

    char mapped[256];
    if (c->filter) {
        if (!c->filter(rel, mapped, sizeof(mapped), c->fctx)) return 0;
    } else {
        snprintf(mapped, sizeof(mapped), "%s", rel);
    }

    char full[512];
    snprintf(full, sizeof(full), "%s/%s", c->root, mapped);
    if (type == '5') {
        if (mkdirs(full)) { set_err("can't create dir %s", full); return -1; }
        return 0;
    }
    if (type != '0' && type != '7') return 0;   // ignore links etc.

    char parent[512];
    snprintf(parent, sizeof(parent), "%s", full);
    char *slash = strrchr(parent, '/');
    if (slash) { *slash = 0; mkdirs(parent); }

    FILE *f = fopen(full, "wb");
    if (!f) { set_err("can't write %s", full); return -1; }
    size_t w = size ? fwrite(data, 1, size, f) : 0;
    fclose(f);
    if (w != size) { set_err("short write %s", full); return -1; }
    c->count++;
    return 0;
}

int tar_unpack_to_dir(const uint8_t *data, size_t len, const char *root,
                      tar_path_filter filter, void *ctx) {
    UnpackCtx c = { root, filter, ctx, 0 };
    if (walk(data, len, unpack_cb, &c)) return -1;
    return c.count;
}

typedef struct { tar_list_cb cb; void *ctx; int n; } ListCtx;

static int list_cb(const char *path, char type, const uint8_t *data, size_t size, void *vctx) {
    (void)data;
    ListCtx *l = vctx;
    if (type == '0' || type == '7') { l->cb(path, size, l->ctx); l->n++; }
    return 0;
}

int tar_list(const uint8_t *data, size_t len, tar_list_cb cb, void *ctx) {
    ListCtx l = { cb, ctx, 0 };
    if (walk(data, len, list_cb, &l)) return -1;
    return l.n;
}

int tar_foreach(const uint8_t *data, size_t len, tar_entry_cb cb, void *ctx) {
    return walk(data, len, cb, ctx);
}
