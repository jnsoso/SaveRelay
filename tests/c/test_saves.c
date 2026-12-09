// Tests the Wii U app's save logic (tar, fingerprints, account mapping, backups, hub client)
// against a real hub.  Usage: test_saves <temp dir> <hub ip:port>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "http.h"
#include "saves.h"

static int failures = 0;
#define CHECK(cond, msg) do { if (cond) printf("  ok   %s\n", msg); else { printf("  FAIL %s\n", msg); failures++; } } while (0)

static void write_file(const char *path, const char *data, size_t len) {
    char dir[512];
    snprintf(dir, sizeof(dir), "%s", path);
    *strrchr(dir, '/') = 0;
    mkdirs(dir);
    FILE *f = fopen(path, "wb");
    fwrite(data, 1, len, f);
    fclose(f);
}

static long file_size(const char *p) {
    struct stat st;
    return stat(p, &st) == 0 ? (long)st.st_size : -1;
}

int main(int argc, char **argv) {
    if (argc < 3) return 2;
    const char *tmp = argv[1], *hub = argv[2];
    char a_root[512], b_root[512], p[600], backups[600];
    snprintf(a_root, sizeof(a_root), "%s/console_a", tmp);
    snprintf(b_root, sizeof(b_root), "%s/console_b", tmp);
    snprintf(backups, sizeof(backups), "%s/backups", tmp);

    // console A: a save with a big file, a small file, a common folder and a name with an accent
    char *big = malloc(70000);
    for (int i = 0; i < 70000; i++) big[i] = (char)(i * 31);
    snprintf(p, sizeof(p), "%s/10143500/user/80000001/save0.dat", a_root); write_file(p, big, 70000);
    snprintf(p, sizeof(p), "%s/10143500/user/80000001/save1.dat", a_root); write_file(p, "slot2", 5);
    snprintf(p, sizeof(p), "%s/10143500/user/common/system.cfg", a_root); write_file(p, "cfg", 3);
    const char *xml = "<menu><shortname_en type=\"string\">Pokk\xc3\xa9n Tournament\xe2\x84\xa2</shortname_en></menu>";
    snprintf(p, sizeof(p), "%s/10143500/meta/meta.xml", a_root); write_file(p, xml, strlen(xml));
    // console B: same game, older save, different account folder
    snprintf(p, sizeof(p), "%s/10143500/user/80000002/save0.dat", b_root); write_file(p, "old", 3);
    snprintf(p, sizeof(p), "%s/10143500/user/80000002/stale.dat", b_root); write_file(p, "old", 3);

    Game a[4], b[4];
    int na = 0, nb = 0;
    saves_scan(a_root, "NAND", a, &na, 4);
    saves_scan(b_root, "USB", b, &nb, 4);
    CHECK(na == 1 && nb == 1, "finds one save on each console");
    CHECK(!strcmp(a[0].title_id, "0005000010143500"), "builds the title id");
    CHECK(!strcmp(a[0].name, "Pokken Tournament"), "reads the game name and cleans up accents/symbols");

    saves_refresh_local(&a[0]);
    saves_refresh_local(&b[0]);
    CHECK(strlen(a[0].local_hash) == 40, "computes a fingerprint");
    CHECK(strcmp(a[0].local_hash, b[0].local_hash) != 0, "different saves have different fingerprints");

    Buffer buf = {0};
    int n = saves_pack(&a[0], &buf);
    CHECK(n == 4, "packs every file (3 save files + meta.xml)");
    HttpResult r;
    snprintf(p, sizeof(p), "/api/save/wiiu/%s?name=Test&device=wiiu", a[0].title_id);
    CHECK(http_post(hub, p, buf.data, buf.len, "application/x-tar", &r) == 0, "uploads to the hub");
    http_result_free(&r);
    buf_free(&buf);

    CHECK(http_get(hub, "/api/list/wiiu", &r) == 0, "lists saves on the hub");
    saves_apply_hub_list(b, nb, (const char *)r.body.data);
    http_result_free(&r);
    CHECK(b[0].hub_version == 1, "sees the hub version");
    CHECK(!strcmp(b[0].hub_hash, a[0].local_hash), "hub fingerprint matches the Wii U's");

    snprintf(p, sizeof(p), "/api/save/wiiu/%s", b[0].title_id);
    CHECK(http_get(hub, p, &r) == 0, "downloads from the hub");
    char bk[600];
    CHECK(saves_backup(&b[0], backups, bk, sizeof(bk)) == 0 && file_size(bk) > 0, "backs up before restoring");
    char acct[16];
    n = saves_restore(&b[0], r.body.data, r.body.len, acct, sizeof(acct));
    CHECK(saves_verify(&b[0], r.body.data, r.body.len) == 0, "every written file reads back the same");
    {   // a file that didn't land correctly is caught
        char bad[600];
        snprintf(bad, sizeof(bad), "%s/10143500/user/80000002/save0.dat", b_root);
        write_file(bad, "corrupt", 7);
        CHECK(saves_verify(&b[0], r.body.data, r.body.len) == 1, "notices a file that didn't save correctly");
        saves_restore(&b[0], r.body.data, r.body.len, acct, sizeof(acct));   // put it right again
    }
    http_result_free(&r);
    CHECK(n == 3, "restores every file");
    CHECK(!strcmp(acct, "80000002"), "maps the save into this console's account folder");
    snprintf(p, sizeof(p), "%s/10143500/user/80000002/save0.dat", b_root);
    CHECK(file_size(p) == 70000, "big file restored intact");
    snprintf(p, sizeof(p), "%s/10143500/user/80000002/stale.dat", b_root);
    CHECK(file_size(p) == -1, "removes old files the downloaded save doesn't have");
    snprintf(p, sizeof(p), "%s/10143500/meta/meta.xml", b_root);
    CHECK(file_size(p) == -1, "never writes meta/");
    saves_refresh_local(&b[0]);
    CHECK(!strcmp(b[0].local_hash, a[0].local_hash), "consoles are in sync afterwards");

    // fingerprint cache: unchanged folder reuses the result, a changed file is noticed
    char before[41];
    snprintf(before, sizeof(before), "%s", b[0].local_hash);
    saves_refresh_local(&b[0]);
    CHECK(!strcmp(b[0].local_hash, before), "cached fingerprint matches");
    snprintf(p, sizeof(p), "%s/10143500/user/80000002/save0.dat", b_root); write_file(p, "changed!", 8);
    saves_refresh_local(&b[0]);
    CHECK(strcmp(b[0].local_hash, before) != 0, "notices a changed save even with the cache");

    CHECK(http_get(hub, "/api/save/wiiu/0005000099999999", &r) != 0 && strstr(r.error, "no save"), "reports missing saves");
    http_result_free(&r);
    CHECK(http_get("127.0.0.1:1", "/api/ping", &r) != 0, "handles an offline hub");
    http_result_free(&r);

    free(big);
    {   // the same game from another region on the hub is matched by name
        Game rg[2];
        memset(rg, 0, sizeof(rg));
        snprintf(rg[0].title_id, sizeof(rg[0].title_id), "0005000010143500");
        snprintf(rg[0].name, sizeof(rg[0].name), "The Wind Waker HD");
        snprintf(rg[1].title_id, sizeof(rg[1].title_id), "0005000010180600");
        snprintf(rg[1].name, sizeof(rg[1].name), "Captain Toad");
        saves_apply_hub_list(rg, 2, "0005000010143600|The Wind Waker HD|3|100|5|Thor|abc|0|\n"
                                    "0005000010180600|Captain Toad|1|100|5|Wii U|def|0|\n");
        CHECK(!strcmp(saves_hub_id(&rg[0]), "0005000010143600") && rg[0].hub_version == 3, "finds the other region's save by name");
        CHECK(!strcmp(saves_hub_id(&rg[1]), "0005000010180600"), "exact ids still match normally");
        saves_apply_hub_list(rg, 2, "0005000010143600|Some Other Game|3|100|5|Thor|abc|0|\n");
        CHECK(rg[0].hub_version == 0 && !strcmp(saves_hub_id(&rg[0]), "0005000010143500"), "doesn't match different games");
    }
    if (failures) { printf("%d FAILED\n", failures); return 1; }
    printf("ALL PASSED\n");
    return 0;
}
