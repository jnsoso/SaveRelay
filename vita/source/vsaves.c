#include "vsaves.h"
#include "sha1.h"

#include <dirent.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define PSP_SAVEDATA "ux0:pspemu/PSP/SAVEDATA"
#define RESAVEDATA   "ux0:data/resavedata"     // reSavedata plugin: <TITLEID>/
#define SAVEDATAPLUS "ux0:data/savegames"      // SavedataPlus plugin: <TITLEID>/SLOT0/

// ---------------------------------------------------------------- small helpers

void vsaves_log(const char *fmt, ...) {
    FILE *f = fopen(SR_DIR "/log.txt", "a");
    if (!f) return;
    time_t t = time(NULL);
    struct tm *tm = localtime(&t);
    if (tm) fprintf(f, "%04d-%02d-%02d %02d:%02d:%02d  ", tm->tm_year + 1900, tm->tm_mon + 1, tm->tm_mday,
                    tm->tm_hour, tm->tm_min, tm->tm_sec);
    va_list ap;
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fputc('\n', f);
    fclose(f);
}

static int is_dir(const char *p) {
    struct stat st;
    return stat(p, &st) == 0 && S_ISDIR(st.st_mode);
}

static int is_file(const char *p) {
    struct stat st;
    return stat(p, &st) == 0 && S_ISREG(st.st_mode);
}

static void copy(char *dst, size_t n, const char *src) { snprintf(dst, n, "%s", src ? src : ""); }

// A PSP game code: 4 letters, 5 digits (ULUS10041). Save folders start with it.
static int psp_code(const char *folder, char out[10]) {
    if (strlen(folder) < 9) return 0;
    for (int i = 0; i < 4; i++) if (folder[i] < 'A' || folder[i] > 'Z') return 0;
    for (int i = 4; i < 9; i++) if (folder[i] < '0' || folder[i] > '9') return 0;
    memcpy(out, folder, 9);
    out[9] = 0;
    return 1;
}

// Vita title ids look the same: PCSE00120, PCSB00245...
static int vita_title(const char *name) {
    char code[10];
    return strlen(name) == 9 && psp_code(name, code);
}

// ---------------------------------------------------------------- PARAM.SFO

int sfo_string(const char *path, const char *key, char *out, size_t outsz) {
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    uint8_t b[16384];
    size_t n = fread(b, 1, sizeof(b), f);
    fclose(f);
    if (n < 20 || memcmp(b, "\0PSF", 4) != 0) return 0;
    uint32_t keys = b[8] | b[9] << 8 | b[10] << 16 | (uint32_t)b[11] << 24;
    uint32_t data = b[12] | b[13] << 8 | b[14] << 16 | (uint32_t)b[15] << 24;
    uint32_t count = b[16] | b[17] << 8 | b[18] << 16 | (uint32_t)b[19] << 24;
    for (uint32_t i = 0; i < count && 20 + i * 16 + 16 <= n; i++) {
        const uint8_t *e = b + 20 + i * 16;
        uint32_t ko = keys + (e[0] | e[1] << 8);
        uint32_t len = e[4] | e[5] << 8 | e[6] << 16 | (uint32_t)e[7] << 24;
        uint32_t off = data + (e[12] | e[13] << 8 | e[14] << 16 | (uint32_t)e[15] << 24);
        if (ko >= n || off >= n || off + len > n) continue;
        if (strncmp((const char *)b + ko, key, n - ko) != 0) continue;
        size_t l = len < outsz - 1 ? len : outsz - 1;
        memcpy(out, b + off, l);
        out[l] = 0;
        // one line, no trailing spaces
        for (char *p = out; *p; p++) if (*p == '\n' || *p == '\r') *p = ' ';
        size_t L = strlen(out);
        while (L && out[L - 1] == ' ') out[--L] = 0;
        return out[0] != 0;
    }
    return 0;
}

// ---------------------------------------------------------------- what goes in a save

// Files that only make sense on this Vita: the PFS keys and the plugin's own bookkeeping.
static int skip_file(const char *rel) {
    return !strncmp(rel, "sce_pfs/", 8) || !strcmp(rel, "sce_sys/sealedkey") || !strcmp(rel, "sce_sys/keystone");
}

typedef struct { char *path; uint8_t *data; size_t size; } Entry;
typedef struct { Entry *e; int n, cap; } Entries;

static void entries_free(Entries *l) {
    for (int i = 0; i < l->n; i++) { free(l->e[i].path); free(l->e[i].data); }
    free(l->e);
    memset(l, 0, sizeof(*l));
}

static int read_file(const char *p, uint8_t **data, size_t *size) {
    FILE *f = fopen(p, "rb");
    if (!f) return -1;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz < 0) { fclose(f); return -1; }
    uint8_t *d = malloc(sz ? (size_t)sz : 1);
    if (!d) { fclose(f); return -1; }
    if (fread(d, 1, (size_t)sz, f) != (size_t)sz) { free(d); fclose(f); return -1; }
    fclose(f);
    *data = d;
    *size = (size_t)sz;
    return 0;
}

// Collect every file under dir. prefix goes in front of the names ("ULUS10041DATA00/").
// With want_data 0 only the newest time / count are worked out.
static int collect(const char *dir, const char *prefix, Entries *out, long *newest, int *files) {
    DIR *d = opendir(dir);
    if (!d) return -1;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        char full[400], rel[300];
        snprintf(full, sizeof(full), "%s/%s", dir, e->d_name);
        snprintf(rel, sizeof(rel), "%s%s", prefix, e->d_name);
        struct stat st;
        if (stat(full, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            char sub[310];
            snprintf(sub, sizeof(sub), "%s/", rel);
            collect(full, sub, out, newest, files);
            continue;
        }
        if (skip_file(rel)) continue;
        if (files) (*files)++;
        if (newest && (long)st.st_mtime > *newest) *newest = (long)st.st_mtime;
        if (!out) continue;
        if (out->n == out->cap) {
            int cap = out->cap ? out->cap * 2 : 32;
            Entry *ne = realloc(out->e, sizeof(Entry) * cap);
            if (!ne) { closedir(d); return -1; }
            out->e = ne;
            out->cap = cap;
        }
        Entry *en = &out->e[out->n];
        if (read_file(full, &en->data, &en->size) != 0) continue;
        en->path = strdup(rel);
        out->n++;
    }
    closedir(d);
    return 0;
}

static int collect_game(const Game *g, Entries *out, long *newest, int *files) {
    if (!strcmp(g->platform, "psp")) {
        for (int i = 0; i < g->nfolders; i++) {
            char dir[300], prefix[64];
            snprintf(dir, sizeof(dir), "%s/%s", g->root, g->folders[i]);
            snprintf(prefix, sizeof(prefix), "%s/", g->folders[i]);
            collect(dir, prefix, out, newest, files);
        }
        return 0;
    }
    return collect(g->root, "", out, newest, files);
}

static int cmp_entry(const void *a, const void *b) {
    return strcmp(((const Entry *)a)->path, ((const Entry *)b)->path);
}

// ---------------------------------------------------------------- tar

static void octal(char *dst, size_t width, unsigned long long v) {
    snprintf(dst, width, "%0*llo", (int)(width - 1), v);
}

static int buf_add(Buffer *b, const void *src, size_t n) {
    if (b->len + n > b->cap) {
        size_t cap = b->cap ? b->cap : 65536;
        while (cap < b->len + n) cap *= 2;
        uint8_t *nd = realloc(b->data, cap);
        if (!nd) return -1;
        b->data = nd;
        b->cap = cap;
    }
    if (src) memcpy(b->data + b->len, src, n);
    else memset(b->data + b->len, 0, n);
    b->len += n;
    return 0;
}

static int tar_add(Buffer *out, const char *name, const uint8_t *data, size_t size) {
    uint8_t h[512];
    memset(h, 0, sizeof(h));
    size_t nl = strlen(name);
    if (nl > 100) {                       // ustar: long names are split into prefix/name
        const char *cut = name + nl - 100;
        const char *slash = strchr(cut, '/');
        if (!slash || slash - name > 155) return -1;
        memcpy(h + 345, name, (size_t)(slash - name));
        memcpy(h, slash + 1, strlen(slash + 1));
    } else {
        memcpy(h, name, nl);
    }
    octal((char *)h + 100, 8, 0644);
    octal((char *)h + 108, 8, 0);
    octal((char *)h + 116, 8, 0);
    octal((char *)h + 124, 12, size);
    octal((char *)h + 136, 12, (unsigned long long)time(NULL));
    memset(h + 148, ' ', 8);
    h[156] = '0';
    memcpy(h + 257, "ustar", 6);
    memcpy(h + 263, "00", 2);
    unsigned sum = 0;
    for (int i = 0; i < 512; i++) sum += h[i];
    snprintf((char *)h + 148, 8, "%06o", sum);
    h[155] = ' ';
    if (buf_add(out, h, 512)) return -1;
    if (size && buf_add(out, data, size)) return -1;
    size_t pad = (512 - size % 512) % 512;
    return pad ? buf_add(out, NULL, pad) : 0;
}

int vsaves_pack(const Game *g, Buffer *out) {
    Entries l = {0};
    collect_game(g, &l, NULL, NULL);
    qsort(l.e, (size_t)l.n, sizeof(Entry), cmp_entry);
    int ok = 0;
    for (int i = 0; i < l.n && !ok; i++) ok = tar_add(out, l.e[i].path, l.e[i].data, l.e[i].size);
    int n = l.n;
    entries_free(&l);
    if (ok || buf_add(out, NULL, 1024)) return -1;
    return n;
}

// ---------------------------------------------------------------- fingerprint

typedef struct { char *path; const uint8_t *data; size_t size; } HEnt;   // tar_foreach reuses its name buffer: copy it
typedef struct { HEnt *e; int n, cap; } HList;

static int hash_cb(const char *path, char type, const uint8_t *data, size_t size, void *ctx) {
    if (type != '0') return 0;
    HList *l = ctx;
    if (l->n == l->cap) {
        int cap = l->cap ? l->cap * 2 : 32;
        HEnt *ne = realloc(l->e, sizeof(HEnt) * cap);
        if (!ne) return 1;
        l->e = ne;
        l->cap = cap;
    }
    l->e[l->n].path = strdup(path);
    if (!l->e[l->n].path) return 1;
    l->e[l->n].data = data;
    l->e[l->n].size = size;
    l->n++;
    return 0;
}

static int cmp_hent(const void *a, const void *b) {
    return strcmp(((const HEnt *)a)->path, ((const HEnt *)b)->path);
}

int vsaves_hash(const uint8_t *tar, size_t len, char out[41]) {
    HList l = {0};
    out[0] = 0;
    if (tar_foreach(tar, len, hash_cb, &l)) {
        for (int i = 0; i < l.n; i++) free(l.e[i].path);
        free(l.e);
        return -1;
    }
    qsort(l.e, (size_t)l.n, sizeof(HEnt), cmp_hent);
    Sha1 s;
    sha1_init(&s);
    for (int i = 0; i < l.n; i++) {
        sha1_update(&s, l.e[i].path, strlen(l.e[i].path) + 1);
        sha1_update(&s, l.e[i].data, l.e[i].size);
        sha1_update(&s, "", 1);
    }
    sha1_final(&s, out);
    for (int i = 0; i < l.n; i++) free(l.e[i].path);
    free(l.e);
    return 0;
}

// Fingerprints are kept between runs: working one out reads the whole save.
typedef struct { char key[80]; long newest; int files; char hash[41]; } Cached;
static Cached g_cache[MAX_GAMES];
static int g_ncache = -1;

static void cache_load(void) {
    g_ncache = 0;
    FILE *f = fopen(SR_DIR "/fingerprints.txt", "r");
    if (!f) return;
    while (g_ncache < MAX_GAMES && fscanf(f, "%79s %ld %d %40s", g_cache[g_ncache].key, &g_cache[g_ncache].newest,
                                         &g_cache[g_ncache].files, g_cache[g_ncache].hash) == 4)
        g_ncache++;
    fclose(f);
}

static void cache_save(void) {
    FILE *f = fopen(SR_DIR "/fingerprints.txt", "w");
    if (!f) return;
    for (int i = 0; i < g_ncache; i++)
        fprintf(f, "%s %ld %d %s\n", g_cache[i].key, g_cache[i].newest, g_cache[i].files, g_cache[i].hash);
    fclose(f);
}

static void fingerprint(Game *g) {
    long newest = 0;
    int files = 0;
    collect_game(g, NULL, &newest, &files);
    g->local_time = newest;
    g->has_local = files > 0;
    if (!files) { g->local_hash[0] = 0; return; }
    if (g_ncache < 0) cache_load();
    char key[80];
    snprintf(key, sizeof(key), "%s/%s", g->platform, g->id);
    for (int i = 0; i < g_ncache; i++) {
        if (strcmp(g_cache[i].key, key)) continue;
        if (g_cache[i].newest == newest && g_cache[i].files == files) { copy(g->local_hash, 41, g_cache[i].hash); return; }
        break;
    }
    Buffer b = {0};
    if (vsaves_pack(g, &b) >= 0) vsaves_hash(b.data, b.len, g->local_hash);
    buf_free(&b);
    int slot = -1;
    for (int i = 0; i < g_ncache; i++) if (!strcmp(g_cache[i].key, key)) slot = i;
    if (slot < 0 && g_ncache < MAX_GAMES) slot = g_ncache++;
    if (slot >= 0) {
        copy(g_cache[slot].key, sizeof(g_cache[slot].key), key);
        g_cache[slot].newest = newest;
        g_cache[slot].files = files;
        copy(g_cache[slot].hash, 41, g->local_hash);
    }
}

// ---------------------------------------------------------------- scanning

const char *vsaves_vita_mode(void) {
    if (is_dir(RESAVEDATA)) return "reSavedata";
    if (is_dir(SAVEDATAPLUS)) return "SavedataPlus";
    return "";
}

static Game *find(Game *games, int count, const char *platform, const char *id) {
    for (int i = 0; i < count; i++)
        if (!strcmp(games[i].platform, platform) && !strcasecmp(games[i].id, id)) return &games[i];
    return NULL;
}

static void vita_title_info(Game *g) {
    char p[200];
    snprintf(p, sizeof(p), "ux0:app/%s/sce_sys/param.sfo", g->id);
    if (!sfo_string(p, "TITLE", g->name, sizeof(g->name)))
        snprintf(g->name, sizeof(g->name), "Vita game %s", g->id);
    snprintf(p, sizeof(p), "ux0:app/%s/sce_sys/icon0.png", g->id);
    if (is_file(p)) copy(g->icon_path, sizeof(g->icon_path), p);
}

int vsaves_scan(Game *games, int max) {
    int count = 0;
    // PSP (Adrenaline)
    DIR *d = opendir(PSP_SAVEDATA);
    if (d) {
        struct dirent *e;
        while ((e = readdir(d))) {
            char code[10];
            const char *n = e->d_name;
            if (n[0] == '.') continue;
            char full[300];
            snprintf(full, sizeof(full), "%s/%s", PSP_SAVEDATA, n);
            if (!is_dir(full)) continue;
            const char *id = psp_code(n, code) ? code : n;
            Game *g = find(games, count, "psp", id);
            if (!g) {
                if (count >= max) break;
                g = &games[count++];
                memset(g, 0, sizeof(*g));
                copy(g->platform, sizeof(g->platform), "psp");
                copy(g->id, sizeof(g->id), id);
                copy(g->root, sizeof(g->root), PSP_SAVEDATA);
            }
            if (g->nfolders < MAX_FOLDERS) copy(g->folders[g->nfolders++], sizeof(g->folders[0]), n);
            char p[360];
            if (!g->name[0]) {
                snprintf(p, sizeof(p), "%s/PARAM.SFO", full);
                sfo_string(p, "TITLE", g->name, sizeof(g->name));
            }
            if (!g->icon_path[0]) {
                snprintf(p, sizeof(p), "%s/ICON0.PNG", full);
                if (is_file(p)) copy(g->icon_path, sizeof(g->icon_path), p);
            }
        }
        closedir(d);
    }
    // Vita games, from the plugin's unencrypted folders
    const char *mode = vsaves_vita_mode();
    int plus = !strcmp(mode, "SavedataPlus");
    const char *base = !strcmp(mode, "reSavedata") ? RESAVEDATA : plus ? SAVEDATAPLUS : NULL;
    if (base && (d = opendir(base))) {
        struct dirent *e;
        while ((e = readdir(d)) && count < max) {
            if (!vita_title(e->d_name)) continue;
            Game *g = &games[count];
            memset(g, 0, sizeof(*g));
            copy(g->platform, sizeof(g->platform), "vita");
            copy(g->id, sizeof(g->id), e->d_name);
            if (plus) snprintf(g->root, sizeof(g->root), "%s/%s/SLOT0", base, e->d_name);
            else snprintf(g->root, sizeof(g->root), "%s/%s", base, e->d_name);
            if (!is_dir(g->root)) continue;
            vita_title_info(g);
            count++;
        }
        closedir(d);
    }
    for (int i = 0; i < count; i++) {
        Game *g = &games[i];
        if (!g->name[0]) snprintf(g->name, sizeof(g->name), "PSP game %s", g->id);
        fingerprint(g);
    }
    cache_save();
    // empty folders aren't saves
    int out = 0;
    for (int i = 0; i < count; i++) if (games[i].has_local) games[out++] = games[i];
    return out;
}

// game|name|version|time|size|device|hash|sent_to_you|your_last_synced_hash
void vsaves_apply_hub(Game *games, int *count, int max, const char *platform, const char *text) {
    const char *p = text;
    while (p && *p) {
        const char *nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        char line[600];
        if (len >= sizeof(line)) len = sizeof(line) - 1;
        memcpy(line, p, len);
        line[len] = 0;
        p = nl ? nl + 1 : NULL;
        char *f[9] = {0};
        int nf = 0;
        char *s = line;
        while (nf < 9) {
            f[nf++] = s;
            char *bar = strchr(s, '|');
            if (!bar) break;
            *bar = 0;
            s = bar + 1;
        }
        if (nf < 6 || !f[0][0]) continue;
        Game *g = find(games, *count, platform, f[0]);
        if (!g) {
            if (*count >= max) continue;
            g = &games[(*count)++];
            memset(g, 0, sizeof(*g));
            copy(g->platform, sizeof(g->platform), platform);
            copy(g->id, sizeof(g->id), f[0]);
            copy(g->name, sizeof(g->name), f[1]);
            if (!strcmp(platform, "psp")) copy(g->root, sizeof(g->root), PSP_SAVEDATA);
            else {
                const char *mode = vsaves_vita_mode();
                if (!strcmp(mode, "SavedataPlus")) snprintf(g->root, sizeof(g->root), "%s/%s/SLOT0", SAVEDATAPLUS, f[0]);
                else snprintf(g->root, sizeof(g->root), "%s/%s", RESAVEDATA, f[0]);
                char sfo[200];
                snprintf(sfo, sizeof(sfo), "ux0:app/%s/sce_sys/icon0.png", f[0]);
                if (is_file(sfo)) copy(g->icon_path, sizeof(g->icon_path), sfo);
            }
        }
        g->on_hub = 1;
        copy(g->hub_name, sizeof(g->hub_name), f[1]);
        g->hub_version = atoi(f[2]);
        g->hub_time = atol(f[3]);
        copy(g->hub_device, sizeof(g->hub_device), f[5]);
        copy(g->hub_hash, sizeof(g->hub_hash), nf > 6 ? f[6] : "");
        g->sent_to_me = nf > 7 && f[7][0] == '1';
        copy(g->base_hash, sizeof(g->base_hash), nf > 8 ? f[8] : "");
        // a better name than the save folder's
        if (!g->has_local || !strncmp(g->name, "PSP game ", 9) || !strncmp(g->name, "Vita game ", 10))
            if (f[1][0] && strcasecmp(f[1], f[0])) copy(g->name, sizeof(g->name), f[1]);
    }
}

void vsaves_states(Game *games, int count) {
    for (int i = 0; i < count; i++) {
        Game *g = &games[i];
        if (!g->on_hub) g->state = ST_LOCAL;
        else if (!g->has_local) g->state = g->sent_to_me ? ST_SENT : ST_AWAY;
        else if (g->hub_hash[0] && !strcmp(g->local_hash, g->hub_hash)) g->state = ST_SYNCED;
        else if (g->sent_to_me) g->state = ST_SENT;
        else if (!g->base_hash[0]) g->state = ST_DIFFERENT;
        else if (!strcmp(g->base_hash, g->hub_hash)) g->state = ST_UPLOAD;       // the hub hasn't moved: you changed it
        else if (!strcmp(g->base_hash, g->local_hash)) g->state = ST_DOWNLOAD;   // you haven't: someone else did
        else g->state = ST_BOTH;
    }
}

// ---------------------------------------------------------------- restore

static int mkdirs_p(const char *path) {
    char tmp[400];
    snprintf(tmp, sizeof(tmp), "%s", path);
    for (char *p = tmp + 5; *p; p++) {      // skip "ux0:/"
        if (*p != '/') continue;
        *p = 0;
        mkdir(tmp, 0777);
        *p = '/';
    }
    mkdir(tmp, 0777);
    return is_dir(path) ? 0 : -1;
}

static void remove_tree(const char *dir) {
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        char p[400];
        snprintf(p, sizeof(p), "%s/%s", dir, e->d_name);
        if (is_dir(p)) { remove_tree(p); rmdir(p); }
        else remove(p);
    }
    closedir(d);
}

int vsaves_backup(const Game *g) {
    if (!g->has_local) return 0;
    Buffer b = {0};
    if (vsaves_pack(g, &b) < 0) { buf_free(&b); return -1; }
    char dir[200], p[260];
    snprintf(dir, sizeof(dir), SR_DIR "/backups/%s/%s", g->platform, g->id);
    if (mkdirs_p(dir)) { buf_free(&b); return -1; }
    snprintf(p, sizeof(p), "%s/%ld.tar", dir, (long)time(NULL));
    FILE *f = fopen(p, "wb");
    int ok = f && fwrite(b.data, 1, b.len, f) == b.len;
    if (f) fclose(f);
    buf_free(&b);
    return ok ? 0 : -1;
}

typedef struct { const char *root; int written; int bad; char err[160]; int is_psp; char folders[MAX_FOLDERS][48]; int nf; } RCtx;

static int safe_rel(const char *p) {
    if (!p[0] || p[0] == '/' || strstr(p, "..") || strchr(p, ':') || strchr(p, '\\')) return 0;
    return 1;
}

static int restore_cb(const char *path, char type, const uint8_t *data, size_t size, void *vctx) {
    RCtx *c = vctx;
    if (type != '0' || !safe_rel(path) || skip_file(path)) return 0;
    if (c->is_psp) {
        const char *slash = strchr(path, '/');
        if (!slash) return 0;                    // PSP saves are always in a save folder
        size_t fl = (size_t)(slash - path);
        if (fl >= 48) return 0;
        int known = 0;
        for (int i = 0; i < c->nf; i++) if (strlen(c->folders[i]) == fl && !strncmp(c->folders[i], path, fl)) known = 1;
        if (!known && c->nf < MAX_FOLDERS) { memcpy(c->folders[c->nf], path, fl); c->folders[c->nf][fl] = 0; c->nf++; }
    }
    char full[400];
    snprintf(full, sizeof(full), "%s/%s", c->root, path);
    char dir[400];
    snprintf(dir, sizeof(dir), "%s", full);
    char *cut = strrchr(dir, '/');
    if (cut) { *cut = 0; mkdirs_p(dir); }
    FILE *f = fopen(full, "wb");
    if (!f || fwrite(data, 1, size, f) != size) {
        if (f) fclose(f);
        snprintf(c->err, sizeof(c->err), "Couldn't write %s", path);
        c->bad = 1;
        return 1;
    }
    fclose(f);
    c->written++;
    return 0;
}

static int check_cb(const char *path, char type, const uint8_t *data, size_t size, void *vctx) {
    RCtx *c = vctx;
    if (type != '0' || !safe_rel(path) || skip_file(path)) return 0;
    char full[400];
    snprintf(full, sizeof(full), "%s/%s", c->root, path);
    uint8_t *d = NULL;
    size_t n = 0;
    if (read_file(full, &d, &n) || n != size || memcmp(d, data, size)) {
        snprintf(c->err, sizeof(c->err), "%s didn't save correctly", path);
        c->bad = 1;
    }
    free(d);
    return c->bad;
}

int vsaves_restore(Game *g, const uint8_t *tar, size_t len, char *err, size_t errsz) {
    RCtx c;
    memset(&c, 0, sizeof(c));
    c.root = g->root;
    c.is_psp = !strcmp(g->platform, "psp");
    if (!c.is_psp && !vsaves_vita_mode()[0]) {
        snprintf(err, errsz, "Vita game saves need the reSavedata plugin (see Help).");
        return -1;
    }
    if (mkdirs_p(g->root)) { snprintf(err, errsz, "Couldn't make the folder %s", g->root); return -1; }
    if (vsaves_backup(g)) { snprintf(err, errsz, "Couldn't back up your current save, so nothing was changed."); return -1; }
    // A download replaces the save: clear out what's there first (it's backed up)
    if (c.is_psp) {
        // only the save folders the download brings, plus this game's own
        for (int i = 0; i < g->nfolders; i++) {
            char p[300];
            snprintf(p, sizeof(p), "%s/%s", g->root, g->folders[i]);
            remove_tree(p);
        }
    } else {
        remove_tree(g->root);
    }
    if (tar_foreach(tar, len, restore_cb, &c) || c.bad) {
        snprintf(err, errsz, "%s. Your old save is in ux0:data/SaveRelay/backups.", c.err[0] ? c.err : "Couldn't write the save");
        return -1;
    }
    c.bad = 0;
    tar_foreach(tar, len, check_cb, &c);
    if (c.bad) { snprintf(err, errsz, "%s. Try again.", c.err); return -1; }
    if (c.is_psp) {
        memcpy(g->folders, c.folders, sizeof(c.folders));
        g->nfolders = c.nf;
    }
    fingerprint(g);
    cache_save();
    return c.written;
}
