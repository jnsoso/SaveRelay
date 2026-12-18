// Renders every SaveRelay Wii U screen to PNG-ready PPM files on a PC,
// using the exact same drawing code as the console app.
//   gcc -O2 -Isource -Isource/shared tools/preview.c source/gfx.c source/ui.c source/fonts.c -lm -o preview
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "ui.h"

static void save_ppm(const Canvas *c, const char *path) {
    FILE *f = fopen(path, "wb");
    fprintf(f, "P6\n%d %d\n255\n", c->w, c->h);
    for (int i = 0; i < c->w * c->h; i++) {
        unsigned p = c->px[i];
        unsigned char rgb[3] = { (p >> 24) & 255, (p >> 16) & 255, (p >> 8) & 255 };   // pixels are 0xRRGGBBAA
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
}

static void game(Game *g, const char *id, const char *name, const char *storage,
                 long local_ago, int hubv, long hub_ago, const char *dev, int same, long now) {
    memset(g, 0, sizeof(*g));
    snprintf(g->title_id, sizeof(g->title_id), "%s", id);
    snprintf(g->name, sizeof(g->name), "%s", name);
    snprintf(g->storage, sizeof(g->storage), "%s", storage);
    g->local_time = now - local_ago;
    snprintf(g->local_hash, sizeof(g->local_hash), "aaaa");
    if (hubv) {
        g->hub_version = hubv;
        g->hub_time = now - hub_ago;
        snprintf(g->hub_device, sizeof(g->hub_device), "%s", dev);
        snprintf(g->hub_hash, sizeof(g->hub_hash), "%s", same ? "aaaa" : "bbbb");
    }
}

int main(int argc, char **argv) {
    const char *out = argc > 1 ? argv[1] : ".";
    static uint32_t big[UI_W * UI_H], small[854 * 480];
    Canvas c = { UI_W, UI_H, big }, s = { 854, 480, small };
    long now = (long)time(NULL);

    Game games[9];
    game(&games[0], "0005000010143500", "The Legend of Zelda: The Wind Waker HD", "USB", 3 * 3600, 4, 40 * 60, "Alex's Thor", 0, now);
    // a stand-in icon: sea, sky and a sail, so the screenshots show real art
    static unsigned int icon0[64 * 64];
    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 64; x++) {
            unsigned r = 40 + y * 2, gg = 120 + y, b = 230 - y;
            if (y > 40) { r = 20; gg = 90 + (x % 8) * 4; b = 200; }
            int dx = x - 30, dy = y - 26;
            if (dx * dx + dy * dy < 140) { r = 245; gg = 245; b = 235; }
            if (x > 40 && x < 52 && y > 12 && y < 40) { r = 230; gg = 70; b = 50; }
            icon0[y * 64 + x] = (r << 16) | (gg << 8) | b;
        }
    games[0].icon = icon0;
    game(&games[1], "000500001010ec00", "Mario Kart 8", "USB", 2 * 86400, 7, 2 * 86400, "wiiu", 1, now);
    game(&games[2], "0005000010176900", "Splatoon", "NAND", 20 * 60, 2, 5 * 86400, "wiiu", 0, now);
    game(&games[3], "000500001010ef00", "Super Smash Bros. for Wii U", "USB", 9 * 86400, 0, 0, "", 0, now);
    game(&games[4], "00050000101c9500", "The Legend of Zelda: Breath of the Wild", "USB", 86400 + 3600, 12, 86400 + 3600, "ayn-thor", 1, now);
    game(&games[5], "000500001012be00", "Pikmin 3", "NAND", 30 * 86400, 0, 0, "", 0, now);
    game(&games[6], "0005000010101c00", "New Super Mario Bros. U", "NAND", 4 * 86400, 1, 4 * 86400, "wiiu", 1, now);
    game(&games[7], "0005000010145d00", "Super Mario 3D World", "USB", 6 * 3600, 3, 6 * 3600, "wiiu", 1, now);
    game(&games[8], "0005000010110e00", "Donkey Kong Country: Tropical Freeze", "USB", 12 * 86400, 0, 0, "", 0, now);

    games[0].hub_for_me = 1;
    strcpy(games[2].base_hash, "cccc");   // Splatoon: changed here and on the hub -> "Both changed"
    App a;
    memset(&a, 0, sizeof(a));
    a.games = games;
    a.count = 9;
    a.now = now;
    a.hub_state = HUB_ONLINE;
    snprintf(a.hub_addr, sizeof(a.hub_addr), "192.168.1.20:8642");
    a.version = "v1.0.0-beta.1";
    a.device_label = "for Wii U";
    { UiTheme t; ui_theme_default(&t); ui_theme_use(&t); }
    a.frame = 10;
    a.ms = 100000;
    char path[512];

#define SHOT(name) do { ui_draw(&c, &a); snprintf(path, sizeof(path), "%s/wiiu_%s_tv.ppm", out, name); save_ppm(&c, path); \
        gfx_downscale(&c, &s); snprintf(path, sizeof(path), "%s/wiiu_%s_gamepad.ppm", out, name); save_ppm(&s, path); } while (0)

    a.view = VIEW_LIST; a.sel = 0;
    snprintf(a.toast, sizeof(a.toast), "Wind Waker HD was sent to this Wii U - press X");
    a.toast_ok = 1; a.toast_start = a.ms - 1000;
    SHOT("0_sent_to_you");
    a.toast_start = 0;
    SHOT("1_list");

    a.view = VIEW_SENDTO; a.sel = 2; a.dest_count = 3; a.dest_sel = 1;
    strcpy(a.dest_id[0], ""); strcpy(a.dest_label[0], "Keep on the hub"); strcpy(a.dest_kind[0], "hub");
    strcpy(a.dest_id[1], "ayn-thor"); strcpy(a.dest_label[1], "Ayn Thor"); strcpy(a.dest_kind[1], "device");
    strcpy(a.dest_id[2], "pc-cemu"); strcpy(a.dest_label[2], "Cemu on this PC"); strcpy(a.dest_kind[2], "pc");
    SHOT("1b_send_to");
    a.sel = 0;

    a.view = VIEW_CONFIRM; a.pending = ACT_DOWNLOAD;
    snprintf(a.dlg_title, sizeof(a.dlg_title), "Download save?");
    snprintf(a.dlg_body, sizeof(a.dlg_body),
             "Replace the save on this Wii U with the newer one from the hub.\n\n"
             "From Alex's Thor:  saved 40 min ago  (v4)\nThis Wii U:  saved 3 h ago\n\n"
             "Your current save is backed up to the SD card first.");
    snprintf(a.dlg_ok, sizeof(a.dlg_ok), "Download");
    SHOT("2_confirm");

    a.view = VIEW_BUSY; snprintf(a.busy_text, sizeof(a.busy_text), "Backing up your current save..."); a.busy_progress = 45;
    SHOT("3_busy");

    a.view = VIEW_MESSAGE; a.msg_ok = 1; a.msg_start = a.ms - 2000;
    snprintf(a.msg_title, sizeof(a.msg_title), "Save downloaded");
    snprintf(a.msg_body, sizeof(a.msg_body), "Wind Waker HD is ready to play with the save from Alex's Thor. A backup of your old save is on the SD card.");
    games[0].hub_hash[0] = 'a'; games[0].hub_hash[1] = 'a'; games[0].hub_hash[2] = 'a'; games[0].hub_hash[3] = 'a';
    SHOT("4_done");

    a.view = VIEW_LIST; a.sel = 3;
    snprintf(a.toast, sizeof(a.toast), "Uploaded Super Smash Bros. for Wii U to the hub");
    a.toast_ok = 1; a.toast_start = a.ms - 1000;
    SHOT("5_list_toast");
    a.toast_start = 0;

    a.view = VIEW_CONFIRM; a.sel = 2; a.pending = ACT_FORCE_UPLOAD;
    snprintf(a.dlg_title, sizeof(a.dlg_title), "Both changed");
    snprintf(a.dlg_body, sizeof(a.dlg_body), "ayn-thor uploaded a different Splatoon save (v3, 2 h ago) since this Wii U last synced.\n"
             "Keep this Wii U's save? The other one stays on the hub - you can get it back with R (History).");
    snprintf(a.dlg_ok, sizeof(a.dlg_ok), "Keep this one");
    SHOT("2b_conflict");

    a.view = VIEW_HISTORY; a.sel = 4; a.hist_count = 5; a.hist_sel = 2;
    { int ids[5] = {12, 11, 10, 9, 8}; long ago[5] = {3600 * 26, 86400 * 3, 86400 * 5, 86400 * 8, 86400 * 12};
      const char *dv[5] = {"ayn-thor", "wiiu", "ayn-thor", "wiiu", "wiiu"};
      snprintf(a.hist_label[2], 61, "Before final boss"); snprintf(a.hist_label[4], 61, "100%% shrines");
      for (int i = 0; i < 5; i++) { a.hist_id[i] = ids[i]; a.hist_time[i] = now - ago[i]; snprintf(a.hist_dev[i], 41, "%s", dv[i]); } }
    SHOT("5b_history");
    a.sel = 3;

    a.view = VIEW_SETTINGS; snprintf(a.edit_digits, sizeof(a.edit_digits), "1921680010208642"); a.edit_cursor = 10;
    SHOT("6_settings");

    a.view = VIEW_LIST; a.sel = 2; a.hub_state = HUB_OFFLINE;
    SHOT("7_offline");

    // A background picture (SR_PICTURE: a hub .wiiu file, 1280x720 RGB), on the list
    if (getenv("SR_PICTURE")) {
        FILE *pf = fopen(getenv("SR_PICTURE"), "rb");
        static unsigned char pic[UI_W * UI_H * 3];
        if (pf && fread(pic, 1, sizeof(pic), pf) == sizeof(pic)) {
            ui_set_picture(pic, 40);
            a.view = VIEW_LIST; a.sel = 0; a.hub_state = HUB_ONLINE;
            SHOT("8_picture");
            ui_set_picture(NULL, 0);
        }
        if (pf) fclose(pf);
    }

    // Animation frames (only with a second argument): the loading spinner and the
    // "done" badge, 30 frames a second, for checking motion on a PC.
    if (argc > 2) {
        unsigned base = a.ms;
        a.hub_state = HUB_ONLINE;
        a.view = VIEW_BUSY; a.busy_progress = -1;
        snprintf(a.busy_text, sizeof(a.busy_text), "Uploading to the hub...");
        for (int f = 0; f < 60; f++) {
            a.ms = base + f * 33;
            ui_draw(&c, &a); snprintf(path, sizeof(path), "%s/anim_busy_%03d.ppm", argv[2], f); save_ppm(&c, path);
        }
        // moving down the list: the highlight glides and the list scrolls smoothly
        a.view = VIEW_LIST; a.sel = 0; a.scroll = 0; a.toast_start = 0;
        for (int f = 0; f < 72; f++) {
            a.ms = base + 2500 + f * 33;
            if (f % 8 == 4 && a.sel < a.count - 1) a.sel++;
            ui_draw(&c, &a); snprintf(path, sizeof(path), "%s/anim_list_%03d.ppm", argv[2], f); save_ppm(&c, path);
        }
        a.view = VIEW_MESSAGE; a.msg_ok = 1; a.msg_start = base + 5000;
        for (int f = 0; f < 36; f++) {
            a.ms = base + 5000 + f * 33;
            ui_draw(&c, &a); snprintf(path, sizeof(path), "%s/anim_done_%03d.ppm", argv[2], f); save_ppm(&c, path);
        }
    }
    return 0;
}
