#include "saves.h"

#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static int is_hex8(const char *s) {
    if (strlen(s) != 8) return 0;
    for (int i = 0; i < 8; i++) if (!isxdigit((unsigned char)s[i])) return 0;
    return 1;
}

// Account folders look like "80000001" .. "8000000c".
static int is_account(const char *s) {
    return is_hex8(s) && s[0] == '8';
}

static int is_dir(const char *p) {
    struct stat st;
    return stat(p, &st) == 0 && S_ISDIR(st.st_mode);
}

// Pull <tag>...</tag> out of meta.xml (good enough; meta.xml is simple).
static int xml_tag(const char *xml, const char *tag, char *out, size_t outsz) {
    char open[64];
    snprintf(open, sizeof(open), "<%s", tag);
    const char *p = strstr(xml, open);
    if (!p) return 0;
    p = strchr(p, '>');
    if (!p) return 0;
    p++;
    const char *e = strchr(p, '<');
    if (!e || e == p) return 0;
    size_t n = (size_t)(e - p);
    if (n >= outsz) n = outsz - 1;
    // flatten newlines, decode the common entities
    size_t o = 0;
    for (size_t i = 0; i < n && o + 1 < outsz; i++) {
        if (p[i] == '\n' || p[i] == '\r') { if (o && out[o - 1] != ' ') out[o++] = ' '; continue; }
        if (!strncmp(p + i, "&amp;", 5)) { out[o++] = '&'; i += 4; continue; }
        if (!strncmp(p + i, "&apos;", 6)) { out[o++] = '\''; i += 5; continue; }
        if (!strncmp(p + i, "&quot;", 6)) { out[o++] = '"'; i += 5; continue; }
        out[o++] = p[i];
    }
    out[o] = 0;
    return o > 0;
}

// The built-in font is ASCII, so turn "Pokkén" into "Pokken" and drop symbols like ™ and ®.
static void ascii_fold(char *s) {
    static const struct { const char *utf8; const char *ascii; } map[] = {
        {"\xc3\xa0","a"},{"\xc3\xa1","a"},{"\xc3\xa2","a"},{"\xc3\xa4","a"},{"\xc3\xa3","a"},{"\xc3\xa5","a"},
        {"\xc3\xa8","e"},{"\xc3\xa9","e"},{"\xc3\xaa","e"},{"\xc3\xab","e"},
        {"\xc3\xac","i"},{"\xc3\xad","i"},{"\xc3\xae","i"},{"\xc3\xaf","i"},
        {"\xc3\xb2","o"},{"\xc3\xb3","o"},{"\xc3\xb4","o"},{"\xc3\xb6","o"},{"\xc3\xb5","o"},{"\xc3\xb8","o"},
        {"\xc3\xb9","u"},{"\xc3\xba","u"},{"\xc3\xbb","u"},{"\xc3\xbc","u"},
        {"\xc3\xb1","n"},{"\xc3\xa7","c"},{"\xc3\x9f","ss"},
        {"\xc3\x80","A"},{"\xc3\x81","A"},{"\xc3\x84","A"},{"\xc3\x89","E"},{"\xc3\x96","O"},{"\xc3\x9c","U"},
        {"\xe2\x80\x99","'"},{"\xe2\x80\x98","'"},{"\xe2\x80\x9c","\""},{"\xe2\x80\x9d","\""},
        {"\xe2\x80\x93","-"},{"\xe2\x80\x94","-"},{"\xe2\x80\xa6","..."},
        {"\xe2\x84\xa2",""},{"\xc2\xae",""},{"\xc2\xa9",""},{"\xc2\xa0"," "},
    };
    char out[256];
    size_t o = 0;
    for (const char *p = s; *p && o + 4 < sizeof(out);) {
        int done = 0;
        for (size_t i = 0; i < sizeof(map) / sizeof(map[0]); i++) {
            size_t n = strlen(map[i].utf8);
            if (!strncmp(p, map[i].utf8, n)) {
                for (const char *a = map[i].ascii; *a && o + 1 < sizeof(out); a++) out[o++] = *a;
                p += n;
                done = 1;
                break;
            }
        }
        if (done) continue;
        unsigned char ch = (unsigned char)*p;
        if (ch < 0x80) { out[o++] = (char)ch; p++; continue; }
        // unknown multi-byte character: skip it whole
        int len = ch >= 0xF0 ? 4 : ch >= 0xE0 ? 3 : ch >= 0xC0 ? 2 : 1;
        for (int k = 0; k < len && *p; k++) p++;
    }
    out[o] = 0;
    // collapse double spaces left by removed symbols
    size_t w = 0;
    for (size_t r = 0; out[r]; r++) {
        if (out[r] == ' ' && (w == 0 || s[w - 1] == ' ')) continue;
        s[w++] = out[r];
    }
    while (w && s[w - 1] == ' ') w--;
    s[w] = 0;
}

static void read_name(const char *save_root, char *name, size_t sz) {
    char path[300];
    snprintf(path, sizeof(path), "%s/meta/meta.xml", save_root);
    FILE *f = fopen(path, "rb");
    if (!f) return;
    char *xml = malloc(65537);
    if (!xml) { fclose(f); return; }
    size_t n = fread(xml, 1, 65536, f);
    fclose(f);
    xml[n] = 0;
    if (!xml_tag(xml, "shortname_en", name, sz))
        xml_tag(xml, "longname_en", name, sz);
    free(xml);
    ascii_fold(name);
}

int saves_scan(const char *root, const char *storage, Game *games, int *count, int max) {
    DIR *d = opendir(root);
    if (!d) return -1;
    struct dirent *e;
    while ((e = readdir(d)) && *count < max) {
        if (!is_hex8(e->d_name)) continue;
        char path[256], user[300];
        snprintf(path, sizeof(path), "%s/%s", root, e->d_name);
        snprintf(user, sizeof(user), "%s/user", path);
        if (!is_dir(user)) continue;

        Game *g = &games[(*count)++];
        memset(g, 0, sizeof(*g));
        snprintf(g->title_id, sizeof(g->title_id), "00050000%s", e->d_name);
        for (char *c = g->title_id; *c; c++) *c = (char)tolower((unsigned char)*c);
        snprintf(g->path, sizeof(g->path), "%s", path);
        snprintf(g->storage, sizeof(g->storage), "%s", storage);
        snprintf(g->name, sizeof(g->name), "%s", g->title_id);
        read_name(path, g->name, sizeof(g->name));
    }
    closedir(d);
    return 0;
}

static int cmp_game(const void *a, const void *b) {
    const Game *x = a, *y = b;
    return strcasecmp(x->name, y->name);
}

void saves_sort(Game *games, int count) {
    qsort(games, (size_t)count, sizeof(Game), cmp_game);
}

const char *saves_hub_id(const Game *g) {
    return g->hub_id[0] ? g->hub_id : g->title_id;
}

static void simple_name(const char *in, char *out, size_t n) {
    size_t j = 0;
    for (; *in && j + 1 < n; in++) {
        char ch = *in;
        if (ch >= 'A' && ch <= 'Z') ch = (char)(ch - 'A' + 'a');
        if ((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9')) out[j++] = ch;
    }
    out[j] = 0;
}

static void fill_hub(Game *g, char **f, int nf) {
    snprintf(g->hub_id, sizeof(g->hub_id), "%s", f[0]);
    g->hub_version = atoi(f[2]);
    g->hub_time = atol(f[3]);
    g->hub_size = atol(f[4]);
    snprintf(g->hub_device, sizeof(g->hub_device), "%s", f[5]);
    snprintf(g->hub_hash, sizeof(g->hub_hash), "%s", nf >= 7 ? f[6] : "");
    g->hub_for_me = nf >= 8 && f[7][0] == '1';
    snprintf(g->base_hash, sizeof(g->base_hash), "%s", nf >= 9 ? f[8] : "");
}

void saves_apply_hub_list(Game *games, int count, const char *text) {
    for (int i = 0; i < count; i++) {
        games[i].hub_version = 0; games[i].hub_hash[0] = 0; games[i].hub_for_me = 0;
        games[i].base_hash[0] = 0; games[i].hub_id[0] = 0;
    }
    // Two passes: first exact title ids, then the same game from another region
    // (e.g. a European copy in Cemu uploaded it), matched by name.
    for (int pass = 0; pass < 2; pass++) {
        const char *line = text;
        while (line && *line) {
            const char *nl = strchr(line, '\n');
            size_t len = nl ? (size_t)(nl - line) : strlen(line);
            char buf[256];
            if (len >= sizeof(buf)) len = sizeof(buf) - 1;
            memcpy(buf, line, len);
            buf[len] = 0;
            line = nl ? nl + 1 : NULL;

            // game_id|name|version|time|size|device|hash|sent_to_you|base_hash
            char *f[9] = {0};
            int nf = 0;
            char *s = buf;
            while (nf < 9) {
                f[nf++] = s;
                char *bar = strchr(s, '|');
                if (!bar) break;
                *bar = 0;
                s = bar + 1;
            }
            if (nf < 6) continue;
            if (pass == 0) {
                for (int i = 0; i < count; i++)
                    if (!strcasecmp(games[i].title_id, f[0])) fill_hub(&games[i], f, nf);
                continue;
            }
            // pass 1: skip ids this console has, or that already matched a game
            int known = 0;
            for (int i = 0; i < count && !known; i++)
                if (!strcasecmp(games[i].title_id, f[0]) || !strcasecmp(games[i].hub_id, f[0])) known = 1;
            if (known) continue;
            char a[64], b[64];
            simple_name(f[1], a, sizeof(a));
            if (strlen(a) < 4) continue;
            for (int i = 0; i < count; i++) {
                if (games[i].hub_id[0]) continue;
                simple_name(games[i].name, b, sizeof(b));
                if (!strcmp(a, b)) { fill_hub(&games[i], f, nf); break; }
            }
        }
    }
}

int saves_pack(const Game *g, Buffer *out) {
    return tar_pack_dir(g->path, out);
}

// ---------------------------------------------------------------- restore

typedef struct {
    char accounts[16][9];
    int  n;
} AccountSet;

static void add_account(AccountSet *s, const char *a) {
    for (int i = 0; i < s->n; i++) if (!strcasecmp(s->accounts[i], a)) return;
    if (s->n < 16) snprintf(s->accounts[s->n++], 9, "%s", a);
}

static void archive_accounts_cb(const char *path, size_t size, void *ctx) {
    (void)size;
    if (strncmp(path, "user/", 5)) return;
    char a[9];
    const char *p = path + 5;
    const char *slash = strchr(p, '/');
    if (!slash || slash - p != 8) return;
    memcpy(a, p, 8);
    a[8] = 0;
    if (is_account(a)) add_account(ctx, a);
}

static void local_accounts(const Game *g, AccountSet *s) {
    char user[300];
    snprintf(user, sizeof(user), "%s/user", g->path);
    DIR *d = opendir(user);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d))) if (is_account(e->d_name)) add_account(s, e->d_name);
    closedir(d);
}

/*
 * Account-folder mapping. Wii U saves live in user/<account id>/ (80000001 is the
 * first account made on a console, 80000002 the second, ...). Cemu uses 80000001 by
 * default. So a save made on Cemu might say 80000001 while your Wii U account is
 * 80000002. Rule:
 *   - archive has exactly one account folder and it exists here -> use it as-is
 *   - archive has exactly one account folder that does NOT exist here
 *       -> write it into this console's account folder (the only one, or the lowest)
 *   - archive has several account folders -> write them as-is (multi-user save)
 */
static int plan(const Game *g, const uint8_t *tar, size_t len, char *src, char *dst, size_t sz) {
    AccountSet arc = {0}, loc = {0};
    if (tar_list(tar, len, archive_accounts_cb, &arc) < 0) return -1;
    local_accounts(g, &loc);
    src[0] = dst[0] = 0;
    if (arc.n != 1) return 0;
    snprintf(src, sz, "%s", arc.accounts[0]);
    for (int i = 0; i < loc.n; i++)
        if (!strcasecmp(loc.accounts[i], arc.accounts[0])) { snprintf(dst, sz, "%s", src); return 0; }
    if (loc.n == 0) { snprintf(dst, sz, "%s", src); return 0; }
    // pick the lowest local account
    const char *best = loc.accounts[0];
    for (int i = 1; i < loc.n; i++) if (strcasecmp(loc.accounts[i], best) < 0) best = loc.accounts[i];
    snprintf(dst, sz, "%s", best);
    return 0;
}

int saves_plan_restore(const Game *g, const uint8_t *tar, size_t len,
                       char *src_account, char *dst_account, size_t sz) {
    return plan(g, tar, len, src_account, dst_account, sz);
}

typedef struct { char src[9]; char dst[9]; } MapCtx;

static int restore_filter(const char *in, char *out, size_t outsz, void *vctx) {
    MapCtx *m = vctx;
    if (strncmp(in, "user/", 5) != 0) return 0;          // never touch meta/
    if (m->src[0] && m->dst[0] && strcasecmp(m->src, m->dst) &&
        !strncasecmp(in + 5, m->src, 8) && (in[13] == '/' || in[13] == 0)) {
        snprintf(out, outsz, "user/%s%s", m->dst, in + 13);
        return 1;
    }
    snprintf(out, outsz, "%s", in);
    return 1;
}

// After a download, remove files the new save doesn't have from the user folders it
// wrote, so the result is exactly the downloaded save (the old one was backed up first).
typedef struct { MapCtx *m; char (*paths)[200]; int n, cap; } Written;

static int written_cb(const char *path, char type, const uint8_t *data, size_t size, void *vctx) {
    (void)data; (void)size;
    Written *w = vctx;
    if (type != '0' && type != '7') return 0;
    char out[200];
    if (!restore_filter(path, out, sizeof(out), w->m)) return 0;
    if (w->n == w->cap) {
        int nc = w->cap ? w->cap * 2 : 64;
        void *np = realloc(w->paths, sizeof(*w->paths) * (size_t)nc);
        if (!np) return -1;
        w->paths = np; w->cap = nc;
    }
    snprintf(w->paths[w->n++], 200, "%s", out);
    return 0;
}

static int was_written(const Written *w, const char *rel) {
    for (int i = 0; i < w->n; i++) if (!strcmp(w->paths[i], rel)) return 1;
    return 0;
}

static void prune(const char *abs, const char *rel, const Written *w) {
    DIR *d = opendir(abs);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        char a[400], r[300];
        snprintf(a, sizeof(a), "%s/%s", abs, e->d_name);
        snprintf(r, sizeof(r), "%s/%s", rel, e->d_name);
        struct stat st;
        if (stat(a, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) prune(a, r, w);
        else if (!was_written(w, r)) remove(a);
    }
    closedir(d);
}

// Read every file the download wrote back from storage and compare it byte for byte.
typedef struct { MapCtx *m; const char *root; int bad; int checked; } VerifyCtx;

static int verify_cb(const char *path, char type, const uint8_t *data, size_t size, void *vctx) {
    VerifyCtx *v = vctx;
    if (type != '0' && type != '7') return 0;
    char out[200];
    if (!restore_filter(path, out, sizeof(out), v->m)) return 0;
    char full[400];
    snprintf(full, sizeof(full), "%s/%s", v->root, out);
    FILE *f = fopen(full, "rb");
    v->checked++;
    if (!f) { v->bad++; return 0; }
    uint8_t buf[4096];
    size_t off = 0, n;
    int same = 1;
    while (same && (n = fread(buf, 1, sizeof(buf), f)) > 0) {
        if (off + n > size || memcmp(buf, data + off, n) != 0) same = 0;
        off += n;
    }
    fclose(f);
    if (!same || off != size) v->bad++;
    return 0;
}

int saves_verify(const Game *g, const uint8_t *tar, size_t len) {
    MapCtx m;
    memset(&m, 0, sizeof(m));
    if (plan(g, tar, len, m.src, m.dst, sizeof(m.src)) < 0) return -1;
    VerifyCtx v = { &m, g->path, 0, 0 };
    if (tar_foreach(tar, len, verify_cb, &v) != 0) return -1;
    return v.bad;
}

int saves_restore(const Game *g, const uint8_t *tar, size_t len, char *target_account, size_t tasz) {
    MapCtx m;
    memset(&m, 0, sizeof(m));
    if (plan(g, tar, len, m.src, m.dst, sizeof(m.src)) < 0) return -1;
    if (target_account) snprintf(target_account, tasz, "%s", m.dst);
    int n = tar_unpack_to_dir(tar, len, g->path, restore_filter, &m);
    if (n <= 0) return n;

    Written w = { &m, NULL, 0, 0 };
    if (tar_foreach(tar, len, written_cb, &w) == 0) {
        // every user/<folder>/ the download wrote into
        for (int i = 0; i < w.n; i++) {
            const char *p = w.paths[i] + 5;            // after "user/"
            const char *slash = strchr(p, '/');
            if (!slash || slash - p >= 64) continue;
            char folder[64];
            snprintf(folder, sizeof(folder), "%.*s", (int)(slash - p), p);
            int seen = 0;
            for (int j = 0; j < i && !seen; j++)
                if (!strncmp(w.paths[j] + 5, folder, strlen(folder)) && w.paths[j][5 + strlen(folder)] == '/') seen = 1;
            if (seen) continue;
            char abs[400], rel[100];
            snprintf(abs, sizeof(abs), "%s/user/%s", g->path, folder);
            snprintf(rel, sizeof(rel), "user/%s", folder);
            prune(abs, rel, &w);
        }
    }
    free(w.paths);
    return n;
}

int saves_backup(const Game *g, const char *backup_dir, char *out_path, size_t outsz) {
    char dir[300];
    snprintf(dir, sizeof(dir), "%s/%s", backup_dir, g->title_id);
    if (mkdirs(dir)) return -1;
    time_t t = time(NULL);
    struct tm *tm = localtime(&t);
    char stamp[32];
    strftime(stamp, sizeof(stamp), "%Y%m%d-%H%M%S", tm);
    snprintf(out_path, outsz, "%s/%s.tar", dir, stamp);

    Buffer b = {0};
    if (tar_pack_dir(g->path, &b) < 0) { buf_free(&b); return -1; }
    FILE *f = fopen(out_path, "wb");
    if (!f) { buf_free(&b); return -1; }
    size_t w = fwrite(b.data, 1, b.len, f);
    fclose(f);
    int ok = (w == b.len) ? 0 : -1;
    buf_free(&b);
    return ok;
}

// ---------------------------------------------------------------- content hash
// A fingerprint of the save's *contents* so every app can tell "already in sync".
// Same algorithm in the hub (Python) and the Android app (Kotlin):
//   take every file under user/, rewrite "user/<account>/x" as "user/*/x",
//   sort by that path, then SHA-1 over  path \0 content \0  for each file.
#include "sha1.h"

typedef struct { char path[200]; const uint8_t *data; size_t size; } HEntry;
typedef struct { HEntry *e; int n, cap; } HList;

static int hash_collect(const char *path, char type, const uint8_t *data, size_t size, void *ctx) {
    HList *l = ctx;
    if (type != '0' && type != '7') return 0;
    if (strncmp(path, "user/", 5)) return 0;
    if (l->n == l->cap) {
        int nc = l->cap ? l->cap * 2 : 64;
        HEntry *ne = realloc(l->e, sizeof(HEntry) * nc);
        if (!ne) return -1;
        l->e = ne; l->cap = nc;
    }
    HEntry *h = &l->e[l->n++];
    const char *rest = path + 5;
    const char *slash = strchr(rest, '/');
    if (slash && slash - rest == 8 && rest[0] == '8') snprintf(h->path, sizeof(h->path), "user/*%s", slash);
    else snprintf(h->path, sizeof(h->path), "%s", path);
    h->data = data;
    h->size = size;
    return 0;
}

static int cmp_hentry(const void *a, const void *b) {
    return strcmp(((const HEntry *)a)->path, ((const HEntry *)b)->path);
}

int saves_content_hash(const uint8_t *tar, size_t len, char out[41]) {
    HList l = {0};
    out[0] = 0;
    if (tar_foreach(tar, len, hash_collect, &l)) { free(l.e); return -1; }
    qsort(l.e, (size_t)l.n, sizeof(HEntry), cmp_hentry);
    Sha1 s;
    sha1_init(&s);
    for (int i = 0; i < l.n; i++) {
        sha1_update(&s, l.e[i].path, strlen(l.e[i].path) + 1);
        sha1_update(&s, l.e[i].data, l.e[i].size);
        sha1_update(&s, "", 1);
    }
    sha1_final(&s, out);
    free(l.e);
    return 0;
}

static void newest_rec(const char *dir, long *newest, int *files) {
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        char p[512];
        snprintf(p, sizeof(p), "%s/%s", dir, e->d_name);
        struct stat st;
        if (stat(p, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) { newest_rec(p, newest, files); continue; }
        (*files)++;
        if ((long)st.st_mtime > *newest) *newest = (long)st.st_mtime;
    }
    closedir(d);
}

// ---------------------------------------------------------------- fingerprint cache
// Working out a save's fingerprint means reading every file in it, which is slow for
// big saves. If nothing in the folder changed (same files, sizes and times), reuse the
// fingerprint from last time. The cache lives in memory and, for the app, on the SD card.

typedef struct { char path[160]; long newest; long long bytes; int files; char hash[41]; } CacheEntry;
#define CACHE_MAX 300
static CacheEntry g_cache[CACHE_MAX];
static int g_cache_n = 0, g_cache_dirty = 0;
static char g_cache_file[200];

static void stamp_rec(const char *dir, long *newest, long long *bytes, int *files) {
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        char p[512];
        snprintf(p, sizeof(p), "%s/%s", dir, e->d_name);
        struct stat st;
        if (stat(p, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) { stamp_rec(p, newest, bytes, files); continue; }
        if ((long)st.st_mtime > *newest) *newest = (long)st.st_mtime;
        *bytes += st.st_size;
        (*files)++;
    }
    closedir(d);
}

void saves_cache_open(const char *file) {
    snprintf(g_cache_file, sizeof(g_cache_file), "%s", file);
    FILE *f = fopen(file, "r");
    if (!f) return;
    char line[300];
    g_cache_n = 0;
    while (g_cache_n < CACHE_MAX && fgets(line, sizeof(line), f)) {
        CacheEntry *c = &g_cache[g_cache_n];
        if (sscanf(line, "%40[0-9a-f] %ld %lld %d %159[^\n]", c->hash, &c->newest, &c->bytes, &c->files, c->path) == 5)
            g_cache_n++;
    }
    fclose(f);
}

void saves_cache_save(void) {
    if (!g_cache_dirty || !g_cache_file[0]) return;
    FILE *f = fopen(g_cache_file, "w");
    if (!f) return;
    for (int i = 0; i < g_cache_n; i++)
        fprintf(f, "%s %ld %lld %d %s\n", g_cache[i].hash, g_cache[i].newest, g_cache[i].bytes, g_cache[i].files, g_cache[i].path);
    fclose(f);
    g_cache_dirty = 0;
}

void saves_refresh_local(Game *g) {
    long newest = 0; long long bytes = 0; int files = 0;
    stamp_rec(g->path, &newest, &bytes, &files);
    CacheEntry *hit = NULL;
    for (int i = 0; i < g_cache_n; i++)
        if (!strcmp(g_cache[i].path, g->path)) { hit = &g_cache[i]; break; }
    if (hit && hit->newest == newest && hit->bytes == bytes && hit->files == files) {
        snprintf(g->local_hash, sizeof(g->local_hash), "%s", hit->hash);
    } else {
        Buffer b = {0};
        g->local_hash[0] = 0;
        if (tar_pack_dir(g->path, &b) >= 0) saves_content_hash(b.data, b.len, g->local_hash);
        buf_free(&b);
        if (g->local_hash[0] && strlen(g->path) < sizeof(hit->path)) {
            if (!hit) hit = g_cache_n < CACHE_MAX ? &g_cache[g_cache_n++] : &g_cache[newest % CACHE_MAX];
            snprintf(hit->path, sizeof(hit->path), "%s", g->path);
            snprintf(hit->hash, sizeof(hit->hash), "%s", g->local_hash);
            hit->newest = newest; hit->bytes = bytes; hit->files = files;
            g_cache_dirty = 1;
        }
    }
    char user[300];
    snprintf(user, sizeof(user), "%s/user", g->path);
    g->local_time = 0;
    int n = 0;
    newest_rec(user, &g->local_time, &n);
    g->local_empty = n == 0;
}

int saves_load_one(const char *save_root, const char *title_id, const char *storage, Game *g) {
    char user[300];
    snprintf(user, sizeof(user), "%s/user", save_root);
    if (!is_dir(user)) return -1;
    memset(g, 0, sizeof(*g));
    snprintf(g->title_id, sizeof(g->title_id), "%s", title_id);
    snprintf(g->path, sizeof(g->path), "%s", save_root);
    snprintf(g->storage, sizeof(g->storage), "%s", storage);
    snprintf(g->name, sizeof(g->name), "%s", title_id);
    read_name(save_root, g->name, sizeof(g->name));
    return 0;
}
