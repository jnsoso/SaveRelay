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

void saves_apply_hub_list(Game *games, int count, const char *text) {
    for (int i = 0; i < count; i++) { games[i].hub_version = 0; games[i].hub_hash[0] = 0; games[i].hub_for_me = 0; games[i].base_hash[0] = 0; }
    const char *line = text;
    while (line && *line) {
        const char *nl = strchr(line, '\n');
        size_t len = nl ? (size_t)(nl - line) : strlen(line);
        char buf[256];
        if (len >= sizeof(buf)) len = sizeof(buf) - 1;
        memcpy(buf, line, len);
        buf[len] = 0;

        // game_id|name|version|time|size|device|hash|sent_to_you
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
        char *hash = nf >= 7 ? f[6] : NULL;   // optional 7th field: content hash
        if (nf >= 6) {
            for (int i = 0; i < count; i++) {
                if (!strcasecmp(games[i].title_id, f[0])) {
                    games[i].hub_version = atoi(f[2]);
                    games[i].hub_time = atol(f[3]);
                    games[i].hub_size = atol(f[4]);
                    snprintf(games[i].hub_device, sizeof(games[i].hub_device), "%s", f[5]);
                    snprintf(games[i].hub_hash, sizeof(games[i].hub_hash), "%s", hash ? hash : "");
                    games[i].hub_for_me = nf >= 8 && f[7][0] == '1';
                    snprintf(games[i].base_hash, sizeof(games[i].base_hash), "%s", nf >= 9 ? f[8] : "");
                }
            }
        }
        line = nl ? nl + 1 : NULL;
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

int saves_restore(const Game *g, const uint8_t *tar, size_t len, char *target_account, size_t tasz) {
    MapCtx m;
    memset(&m, 0, sizeof(m));
    if (plan(g, tar, len, m.src, m.dst, sizeof(m.src)) < 0) return -1;
    if (target_account) snprintf(target_account, tasz, "%s", m.dst);
    return tar_unpack_to_dir(tar, len, g->path, restore_filter, &m);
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

static void newest_rec(const char *dir, long *newest) {
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        char p[512];
        snprintf(p, sizeof(p), "%s/%s", dir, e->d_name);
        struct stat st;
        if (stat(p, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) newest_rec(p, newest);
        else if ((long)st.st_mtime > *newest) *newest = (long)st.st_mtime;
    }
    closedir(d);
}

void saves_refresh_local(Game *g) {
    Buffer b = {0};
    g->local_hash[0] = 0;
    if (tar_pack_dir(g->path, &b) >= 0) saves_content_hash(b.data, b.len, g->local_hash);
    buf_free(&b);
    char user[300];
    snprintf(user, sizeof(user), "%s/user", g->path);
    g->local_time = 0;
    newest_rec(user, &g->local_time);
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
