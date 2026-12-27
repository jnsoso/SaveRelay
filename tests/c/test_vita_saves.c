// Tests the PS Vita app's save code (finding saves, packing, fingerprints, restoring) on a PC.
// Runs in an empty folder: "ux0:..." paths are just folders there.  Usage: test_vita_saves
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "vsaves.h"

static int failures = 0;
#define CHECK(cond, msg) do { if (cond) printf("  ok   %s\n", msg); else { printf("  FAIL %s\n", msg); failures++; } } while (0)

static void write_file(const char *path, const void *data, size_t len) {
    char dir[512];
    snprintf(dir, sizeof(dir), "%s", path);
    *strrchr(dir, '/') = 0;
    mkdirs(dir);
    FILE *f = fopen(path, "wb");
    fwrite(data, 1, len, f);
    fclose(f);
}
static int file_is(const char *path, const char *want) {
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    char b[256] = {0};
    size_t n = fread(b, 1, sizeof(b) - 1, f);
    fclose(f);
    return n == strlen(want) && !memcmp(b, want, n);
}
static int exists(const char *p) { struct stat st; return stat(p, &st) == 0; }

// A PARAM.SFO with one text value, like a PSP save has.
static void write_sfo(const char *path, const char *key, const char *val) {
    unsigned char b[256] = {0};
    size_t kl = strlen(key) + 1, vl = strlen(val) + 1;
    memcpy(b, "\0PSF", 4);
    b[4] = 1; b[5] = 1;
    unsigned keys = 20 + 16, data = keys + (unsigned)((kl + 3) & ~3u);
    b[8] = keys; b[12] = data; b[16] = 1;
    unsigned char *e = b + 20;
    e[0] = 0; e[2] = 4; e[3] = 2;   // key offset 0, utf8 text
    e[4] = (unsigned char)vl; e[8] = 128;
    e[12] = 0;
    memcpy(b + keys, key, kl);
    memcpy(b + data, val, vl);
    write_file(path, b, data + 128);
}

static Game *find(Game *g, int n, const char *plat, const char *id) {
    for (int i = 0; i < n; i++) if (!strcmp(g[i].platform, plat) && !strcmp(g[i].id, id)) return &g[i];
    return NULL;
}

int main(void) {
    static Game games[MAX_GAMES];
    mkdirs(SR_DIR);
    // two save slots of one PSP game, plus another game
    write_sfo("ux0:pspemu/PSP/SAVEDATA/ULUS10041DATA00/PARAM.SFO", "TITLE", "Test Racer");
    write_file("ux0:pspemu/PSP/SAVEDATA/ULUS10041DATA00/DATA.BIN", "slot zero", 9);
    write_file("ux0:pspemu/PSP/SAVEDATA/ULUS10041DATA01/DATA.BIN", "slot one", 8);
    write_file("ux0:pspemu/PSP/SAVEDATA/NPJH50001SYS/SYS.BIN", "sys", 3);
    // a Vita save unlocked by reSavedata
    write_file("ux0:data/resavedata/PCSE00120/savedata.bin", "vita save", 9);
    write_file("ux0:data/resavedata/PCSE00120/sce_sys/sealedkey", "secret", 6);
    write_file("ux0:data/resavedata/NOTATITLE/x.bin", "x", 1);

    printf("scan\n");
    int n = vsaves_scan(games, MAX_GAMES);
    Game *racer = find(games, n, "psp", "ULUS10041"), *sys = find(games, n, "psp", "NPJH50001"), *vita = find(games, n, "vita", "PCSE00120");
    CHECK(n == 3, "finds 2 PSP games and 1 Vita game");
    CHECK(racer && racer->nfolders == 2, "keeps a game's save slots together");
    CHECK(racer && !strcmp(racer->name, "Test Racer"), "reads the game's name from PARAM.SFO");
    CHECK(sys && !strcmp(sys->name, "PSP game NPJH50001"), "names a game without PARAM.SFO by its code");
    CHECK(vita && !strcmp(vsaves_vita_mode(), "reSavedata"), "finds Vita saves in reSavedata's folder");
    CHECK(racer && racer->local_hash[0], "works out a fingerprint");

    printf("pack\n");
    Buffer b = {0};
    int files = vsaves_pack(racer, &b);
    CHECK(files == 3, "packs every file of both slots");
    char h[41];
    vsaves_hash(b.data, b.len, h);
    CHECK(!strcmp(h, racer->local_hash), "the fingerprint is the packed save's");
    printf("HASH psp ULUS10041 %s\n", h);
    FILE *t = fopen("racer.tar", "wb");
    fwrite(b.data, 1, b.len, t);
    fclose(t);
    Buffer vb = {0};
    CHECK(vsaves_pack(vita, &vb) == 1, "leaves the Vita's own keys out of a Vita save");
    buf_free(&vb);

    printf("hub states\n");
    char list[600];
    snprintf(list, sizeof(list),
             "ULUS10041|Test Racer|3|1700000000|100|Ayn Thor|%s|0|%s\n"
             "NPJH50001|Sys|1|1700000000|10|Ayn Thor|hubhash|0|basehash\n"
             "ULES00001|Hub Only|1|1700000000|10|Ayn Thor|abc|1|\n",
             racer->local_hash, racer->local_hash);
    vsaves_apply_hub(games, &n, MAX_GAMES, "psp", list);
    vsaves_states(games, n);
    racer = find(games, n, "psp", "ULUS10041");
    sys = find(games, n, "psp", "NPJH50001");
    Game *away = find(games, n, "psp", "ULES00001");
    CHECK(racer && racer->state == ST_SYNCED, "the same save as the hub is Synced");
    CHECK(sys && sys->state == ST_BOTH, "changed here and on the hub is Both changed");
    CHECK(away && away->state == ST_SENT && !strcmp(away->name, "Hub Only"), "a save sent from another device shows up");
    CHECK(vita && find(games, n, "vita", "PCSE00120")->state == ST_LOCAL, "a save only here is Not on hub");

    printf("restore\n");
    write_file("ux0:pspemu/PSP/SAVEDATA/ULUS10041DATA00/DATA.BIN", "changed!!", 9);
    write_file("ux0:pspemu/PSP/SAVEDATA/ULUS10041DATA01/EXTRA.BIN", "junk", 4);
    char err[200] = "";
    int w = vsaves_restore(racer, b.data, b.len, err, sizeof(err));
    CHECK(w == 3, "writes the save back");
    CHECK(file_is("ux0:pspemu/PSP/SAVEDATA/ULUS10041DATA00/DATA.BIN", "slot zero"), "puts the hub's copy in place");
    CHECK(!exists("ux0:pspemu/PSP/SAVEDATA/ULUS10041DATA01/EXTRA.BIN"), "a download replaces the save (old extra files go)");
    CHECK(file_is("ux0:pspemu/PSP/SAVEDATA/NPJH50001SYS/SYS.BIN", "sys"), "leaves other games alone");
    CHECK(exists(SR_DIR "/backups/psp/ULUS10041"), "backs up the old save first");
    CHECK(!strcmp(racer->local_hash, h), "the fingerprint matches after restoring");

    printf("restore a game that isn't here yet\n");
    w = vsaves_restore(away, b.data, b.len, err, sizeof(err));
    CHECK(w == 3 && away->nfolders == 2, "makes the save folders");

    printf("bad paths\n");
    // a tar trying to write outside the save folder is ignored
    Buffer evil = {0};
    {
        unsigned char hdr[512] = {0};
        strcpy((char *)hdr, "../../escape.txt");
        memcpy(hdr + 124, "00000000004", 11);
        hdr[156] = '0';
        memcpy(hdr + 257, "ustar", 5);
        unsigned sum = 0;
        memset(hdr + 148, ' ', 8);
        for (int i = 0; i < 512; i++) sum += hdr[i];
        snprintf((char *)hdr + 148, 8, "%06o", sum);
        unsigned char blk[512] = "evil";
        evil.data = malloc(512 * 4);
        memset(evil.data, 0, 512 * 4);
        memcpy(evil.data, hdr, 512);
        memcpy(evil.data + 512, blk, 512);
        evil.len = 512 * 4;
    }
    vsaves_restore(vita, evil.data, evil.len, err, sizeof(err));
    CHECK(!exists("escape.txt") && !exists("ux0:data/escape.txt"), "never writes outside the save folder");
    free(evil.data);
    buf_free(&b);

    if (failures) { printf("%d FAILED\n", failures); return 1; }
    printf("ALL PASSED\n");
    return 0;
}
