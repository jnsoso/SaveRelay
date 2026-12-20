// SaveRelay Auto-Backup - an Aroma plugin.
// When you finish playing a Wii U game, it quietly uploads that game's save to your
// SaveRelay Hub (only if it changed), shows a small notification, and records how long
// you played. Uses the same settings file as the SaveRelay app (SD:/wiiu/saverelay/config.txt).
#include <wups.h>

#include <coreinit/thread.h>
#include <coreinit/time.h>
#include <coreinit/title.h>
#include <mocha/mocha.h>
#include <notifications/notifications.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>

extern "C" {
#include "http.h"
#include "saves.h"
}

WUPS_PLUGIN_NAME("SaveRelay Auto-Backup");
WUPS_PLUGIN_DESCRIPTION("Backs up your save to the SaveRelay Hub after you play.");
WUPS_PLUGIN_VERSION("v1.0.0-beta.1");
WUPS_PLUGIN_AUTHOR("SaveRelay contributors");
WUPS_PLUGIN_LICENSE("MIT");

WUPS_USE_WUT_DEVOPTAB();

#define CONFIG_PATH "fs:/vol/external01/wiiu/saverelay/config.txt"

// Plugin memory survives switching between apps, so we remember what was playing.
static uint64_t g_last_title = 0;
static long     g_last_start = 0;

// The worker that runs while you're back on the Wii U Menu.
static OSThread g_thread;
static uint8_t  g_stack[0x10000] __attribute__((aligned(16)));
static bool     g_thread_running = false;
static volatile bool g_worker_done = false;
static uint64_t g_job_title = 0;
static long     g_job_start = 0;
static long     g_job_seconds = 0;
static bool     g_job_now_playing = false;   // true: just tell the hub what started

static bool g_notify_ok = false;

static void notify(const char *text) {
    if (g_notify_ok) NotificationModule_AddInfoNotification(text);
}

struct Config {
    char server[64];
    char device[41];
    bool enabled;
};

static bool load_config(Config &c) {
    c.server[0] = 0;
    snprintf(c.device, sizeof(c.device), "wiiu");
    c.enabled = true;
    FILE *f = fopen(CONFIG_PATH, "r");
    if (!f) return false;
    char line[128];
    while (fgets(line, sizeof(line), f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (!strncmp(line, "server=", 7)) snprintf(c.server, sizeof(c.server), "%s", line + 7);
        else if (!strncmp(line, "device=", 7) && line[7]) snprintf(c.device, sizeof(c.device), "%s", line + 7);
        else if (!strncmp(line, "autobackup=", 11)) c.enabled = line[11] != '0';
    }
    fclose(f);
    return c.server[0] != 0;
}

// Find the save folder for a title on NAND or USB and fill in a Game.
static bool find_game(uint64_t title, Game *g) {
    char tid[17];
    snprintf(tid, sizeof(tid), "%016llx", (unsigned long long)title);
    const char *roots[2] = { "storage_mlc01:/usr/save/00050000", "storage_usb01:/usr/save/00050000" };
    const char *labels[2] = { "NAND", "USB" };
    for (int i = 0; i < 2; i++) {
        char path[256];
        snprintf(path, sizeof(path), "%s/%s", roots[i], tid + 8);
        if (saves_load_one(path, tid, labels[i], g) == 0) return true;
    }
    return false;
}

static bool is_game(uint64_t title) {
    return (title >> 32) == 0x00050000;   // retail games and eShop titles (not system apps or homebrew)
}

// "Now playing": tell the hub which game just started, so its page can show it live.
static void report_now_playing(const Config &cfg) {
    char title_id[17], dev[100], path[300];
    snprintf(title_id, sizeof(title_id), "%016llx", (unsigned long long)g_job_title);
    url_encode(cfg.device, dev, sizeof(dev));
    snprintf(path, sizeof(path), "/api/nowplaying?device=%s&platform=wiiu&game=%s&start=%ld", dev, title_id, g_job_start);
    for (int attempt = 0; attempt < 5; attempt++) {
        HttpResult r;
        int ok = http_get(cfg.server, path, &r) == 0;
        http_result_free(&r);
        if (ok) return;
        OSSleepTicks(OSSecondsToTicks(4));   // the game may still be bringing the network up
    }
}

static int worker_body() {
    // Give the network a moment to come up.
    OSSleepTicks(OSSecondsToTicks(4));

    Config cfg;
    if (!load_config(cfg) || !cfg.enabled) return 0;

    if (g_job_now_playing) {
        report_now_playing(cfg);
        return 0;
    }

    if (Mocha_InitLibrary() != MOCHA_RESULT_SUCCESS) return 0;
    Mocha_MountFS("storage_mlc01", nullptr, "/vol/storage_mlc01");
    bool usb = Mocha_MountFS("storage_usb01", nullptr, "/vol/storage_usb01") == MOCHA_RESULT_SUCCESS;

    char title_id[17];
    snprintf(title_id, sizeof(title_id), "%016llx", (unsigned long long)g_job_title);
    char dev[100];
    url_encode(cfg.device, dev, sizeof(dev));

    // 1. Record play time (cheap, do it first).
    char path[512];
    HttpResult r;
    bool online = false;
    for (int attempt = 0; attempt < 4 && !online; attempt++) {
        snprintf(path, sizeof(path), "/api/playtime?platform=wiiu&game=%s&device=%s&start=%ld&seconds=%ld",
                 title_id, dev, g_job_start, g_job_seconds);
        online = http_get(cfg.server, path, &r) == 0;
        http_result_free(&r);
        if (!online) OSSleepTicks(OSSecondsToTicks(3));
    }

    Game *g = new Game;
    if (online && find_game(g_job_title, g)) {
        // 2. Is the hub's copy already the same? Then there's nothing to do.
        saves_refresh_local(g);
        snprintf(path, sizeof(path), "/api/list/wiiu?device=%s", dev);
        if (http_get(cfg.server, path, &r) == 0) saves_apply_hub_list(g, 1, (const char *)r.body.data);
        http_result_free(&r);

        bool same = g->hub_version && g->hub_hash[0] && !strcmp(g->hub_hash, g->local_hash);
        // Another device changed this save too since this Wii U last synced. The plugin can't ask,
        // so it keeps both: this one becomes the newest version, the other stays in the history.
        bool both_changed = g->base_hash[0] && strcmp(g->local_hash, g->base_hash) && strcmp(g->hub_hash, g->base_hash);
        if (!same && g->local_hash[0]) {
            Buffer b = {0, 0, 0};
            if (saves_pack(g, &b) >= 0) {
                char name[200];
                url_encode(g->name, name, sizeof(name));
                snprintf(path, sizeof(path), "/api/save/wiiu/%s?name=%s&device=%s&force=1", saves_hub_id(g), name, dev);
                if (http_post(cfg.server, path, b.data, b.len, "application/x-tar", &r) == 0) {
                    char msg[200];
                    if (both_changed)
                        snprintf(msg, sizeof(msg), "SaveRelay: backed up %.50s - %.30s changed it too, both are on the hub",
                                 g->name, g->hub_device);
                    else
                        snprintf(msg, sizeof(msg), "SaveRelay: backed up %.60s", g->name);
                    notify(msg);
                } else {
                    notify("SaveRelay: couldn't reach the hub - your save wasn't backed up");
                }
                http_result_free(&r);
            }
            buf_free(&b);
        }
        free(g->icon);
    } else if (!online) {
        notify("SaveRelay: hub not found - is it running on your PC?");
    }
    delete g;

    Mocha_UnmountFS("storage_mlc01");
    if (usb) Mocha_UnmountFS("storage_usb01");
    Mocha_DeInitLibrary();

    // Went straight from one game into another? Report the new one as "now playing" too.
    if (is_game(g_last_title)) {
        g_job_title = g_last_title;
        g_job_start = g_last_start;
        report_now_playing(cfg);
    }
    return 0;
}

static int worker(int, const char **) {
    int r = worker_body();
    g_worker_done = true;
    return r;
}

// Wait for the backup to finish, but never hold up the console for long: if the
// network is slow, leave the backup running in the background and carry on.
static void wait_for_worker(int max_seconds = 8) {
    if (!g_thread_running) return;
    for (int i = 0; i < max_seconds * 20 && !g_worker_done; i++)
        OSSleepTicks(OSMillisecondsToTicks(50));
    if (g_worker_done) {
        int ret;
        OSJoinThread(&g_thread, &ret);
        g_thread_running = false;
    }
}


static void finish_app_update();

INITIALIZE_PLUGIN() {
    g_notify_ok = NotificationModule_InitLibrary() == NOTIFICATION_MODULE_RESULT_SUCCESS;
    finish_app_update();   // at power-on, before the Wii U Menu has SaveRelay's file open
}

// The SaveRelay app can't overwrite its own .wuhb while it's running, so an update is
// saved next to it as "saverelay.wuhb.new". Swap it in as soon as SaveRelay closes: the
// Wii U Menu starting right after is our cue, so no restart is needed.
#define APP_PATH "fs:/vol/external01/wiiu/apps/saverelay.wuhb"
// One line per try in SD:/wiiu/saverelay/update_log.txt, so a stuck update can be explained.
static void update_log(const char *what) {
    FILE *f = fopen("fs:/vol/external01/wiiu/saverelay/update_log.txt", "a");
    if (!f) return;
    fprintf(f, "%ld %s\n", (long)time(nullptr), what);
    fclose(f);
}

static void finish_app_update() {
    const char *fresh = APP_PATH ".new", *old = APP_PATH ".old";
    FILE *f = fopen(fresh, "rb");
    if (!f) return;
    fclose(f);
    remove(old);
    FILE *cur = fopen(APP_PATH, "rb");
    if (cur) {
        fclose(cur);
        if (rename(APP_PATH, old) != 0) { update_log("app file busy, will try again"); return; }
    }
    if (rename(fresh, APP_PATH) != 0) { rename(old, APP_PATH); update_log("couldn't put the new app in place"); return; }
    remove(old);
    remove(APP_PATH ".download");      // left behind by early versions
    update_log("update installed");
}

DEINITIALIZE_PLUGIN() {
    if (g_thread_running) { int ret; OSJoinThread(&g_thread, &ret); g_thread_running = false; }
    if (g_notify_ok) NotificationModule_DeInitLibrary();
}

ON_APPLICATION_START() {
    wait_for_worker(0);   // tidy up a finished backup from earlier
    if (!is_game(OSGetTitleID())) finish_app_update();   // e.g. at the Wii U Menu
    uint64_t now_title = OSGetTitleID();
    long now = (long)time(nullptr);

    // Something was playing before this app started: back it up now.
    // Otherwise, if a game is starting, tell the hub it's "now playing".
    bool backup = g_last_title && is_game(g_last_title) && g_last_title != now_title;
    bool starting_game = is_game(now_title) && !backup;
    if ((backup || starting_game) && !g_thread_running) {
        g_job_now_playing = !backup;
        g_job_title = backup ? g_last_title : now_title;
        g_job_start = backup ? g_last_start : now;
        g_job_seconds = backup ? now - g_last_start : 0;
        if (OSCreateThread(&g_thread, worker, 0, nullptr, g_stack + sizeof(g_stack), sizeof(g_stack), 16,
                           OS_THREAD_ATTRIB_AFFINITY_ANY)) {
            g_worker_done = false;
            OSSetThreadName(&g_thread, "SaveRelay backup");
            OSResumeThread(&g_thread);
            g_thread_running = true;
        }
    }
    g_last_title = now_title;
    g_last_start = now;
}

ON_APPLICATION_REQUESTS_EXIT() {
    // Don't let the next app start while we're still writing to the network.
    wait_for_worker();
}
