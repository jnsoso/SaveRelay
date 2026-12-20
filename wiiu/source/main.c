// SaveRelay for Wii U (Aroma). Console-specific code: screen, input, filesystem mounting.
// Everything visual lives in ui.c, save logic in saves.c, networking in http.c.
#include <coreinit/cache.h>
#include <coreinit/event.h>
#include <coreinit/memdefaultheap.h>
#include <coreinit/mutex.h>
#ifdef SR_GPU
#include <gx2/mem.h>
#include <gx2/surface.h>
#include <gx2/swap.h>
#include <gx2/enum.h>
#include <whb/gfx.h>
#endif
#include <coreinit/memfrmheap.h>
#include <coreinit/memheap.h>
#include <coreinit/screen.h>
#include <coreinit/systeminfo.h>
#include <coreinit/thread.h>
#include <coreinit/time.h>
#include <mocha/mocha.h>
#include <padscore/kpad.h>
#include <padscore/wpad.h>
#include <sysapp/launch.h>
#include <vpad/input.h>
#include <whb/proc.h>
#include <proc_ui/procui.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#include "http.h"
#include "saves.h"
#include "ui.h"

#define APP_VERSION  "v1.0.0-beta.3"
#define SD_DIR       "fs:/vol/external01/wiiu/saverelay"
#define CONFIG_PATH  SD_DIR "/config.txt"
#define APP_PATH     "fs:/vol/external01/wiiu/apps/saverelay.wuhb"
#define PLUGIN_PATH  "fs:/vol/external01/wiiu/environments/aroma/plugins/SaveRelayAutoBackup.wps"
#define BACKUP_DIR   SD_DIR "/backups"
#define MLC_SAVES    "storage_mlc01:/usr/save/00050000"
#define USB_SAVES    "storage_usb01:/usr/save/00050000"

static Game     g_games[MAX_GAMES];
static App      g_app;
static uint32_t g_canvas_px[UI_W * UI_H] __attribute__((aligned(64)));
static uint32_t g_drc_px[854 * 480];
static Canvas   g_canvas = { UI_W, UI_H, g_canvas_px, 0 };
static Canvas   g_drc    = { 854, 480, g_drc_px, 0 };
static void    *g_tv_buf, *g_drc_buf;
static uint32_t g_tv_size, g_drc_size;
static char     g_device_name[41] = "wiiu";
static int      g_autobackup = 1;   // used by the auto-backup plugin
static char     g_retry_target[41]; // "Send to" target to reuse if a conflict upload is confirmed
static int      g_usb_mounted;

// ---------------------------------------------------------------- screen

// The screen's memory lives in MEM1 and is handed back every time SaveRelay leaves the
// foreground (the same way wut's own console does it). The Wii U Menu needs that memory
// to start; keeping it is the likely reason HOME froze the whole console.
#define SCREEN_HEAP_TAG 0x53524C59u
static int g_has_screen;
static uint32_t screen_acquired(void *ctx) {
    (void)ctx;
    MEMHeapHandle heap = MEMGetBaseHeapHandle(MEM_BASE_HEAP_MEM1);
    MEMRecordStateForFrmHeap(heap, SCREEN_HEAP_TAG);
    g_tv_buf = MEMAllocFromFrmHeapEx(heap, g_tv_size, 0x100);
    g_drc_buf = MEMAllocFromFrmHeapEx(heap, g_drc_size, 0x100);
    if (g_tv_buf) OSScreenSetBufferEx(SCREEN_TV, g_tv_buf);
    if (g_drc_buf) OSScreenSetBufferEx(SCREEN_DRC, g_drc_buf);
    g_has_screen = g_tv_buf && g_drc_buf;
    return 0;
}
static uint32_t screen_released(void *ctx) {
    (void)ctx;
    g_has_screen = 0;
    MEMFreeByStateToFrmHeap(MEMGetBaseHeapHandle(MEM_BASE_HEAP_MEM1), SCREEN_HEAP_TAG);
    g_tv_buf = g_drc_buf = NULL;
    return 0;
}

#ifdef SR_GPU
// The GPU test build: the Wii U's graphics chip shows each finished frame, in step with the
// TV's refresh (no tearing), from two plain pixel buffers the CPU draws into. wut's WHBGfx
// sets up the screens and hands their memory back whenever SaveRelay goes to the background.
static GX2ColorBuffer g_tv_cb, g_drc_cb;
static uint32_t *g_tv_img, *g_drc_img;
static int g_tv_img_pitch, g_drc_img_pitch, g_gpu_ok;

static int make_cb(GX2ColorBuffer *cb, int w, int h, GX2SurfaceUse use, uint32_t **img, int *pitch) {
    memset(cb, 0, sizeof(*cb));
    cb->surface.dim = GX2_SURFACE_DIM_TEXTURE_2D;
    cb->surface.width = w;
    cb->surface.height = h;
    cb->surface.depth = 1;
    cb->surface.mipLevels = 1;
    cb->surface.format = GX2_SURFACE_FORMAT_UNORM_R8_G8_B8_A8;
    cb->surface.aa = GX2_AA_MODE1X;
    cb->surface.use = use;
    cb->surface.tileMode = GX2_TILE_MODE_LINEAR_ALIGNED;    // plain rows the CPU can write
    cb->viewNumSlices = 1;
    GX2CalcSurfaceSizeAndAlignment(&cb->surface);
    GX2InitColorBufferRegs(cb);
    *img = (uint32_t *)MEMAllocFromDefaultHeapEx(cb->surface.imageSize, cb->surface.alignment < 256 ? 256 : cb->surface.alignment);
    if (!*img) return 0;
    memset(*img, 0, cb->surface.imageSize);
    DCFlushRange(*img, cb->surface.imageSize);
    cb->surface.image = *img;
    *pitch = (int)cb->surface.pitch;
    return 1;
}

static uint32_t gpu_acquired(void *ctx) { (void)ctx; g_has_screen = g_gpu_ok; return 0; }
static uint32_t gpu_released(void *ctx) { (void)ctx; g_has_screen = 0; return 0; }

static void screen_init(void) {
    g_gpu_ok = WHBGfxInit() &&
               make_cb(&g_tv_cb, UI_W, UI_H, GX2_SURFACE_USE_TEXTURE_COLOR_BUFFER_TV, &g_tv_img, &g_tv_img_pitch) &&
               make_cb(&g_drc_cb, 854, 480, GX2_SURFACE_USE_TEXTURE_COLOR_BUFFER_TV, &g_drc_img, &g_drc_img_pitch);
    g_has_screen = g_gpu_ok;
    ProcUIRegisterCallback(PROCUI_CALLBACK_ACQUIRE, gpu_acquired, NULL, 50);
    ProcUIRegisterCallback(PROCUI_CALLBACK_RELEASE, gpu_released, NULL, 50);
}

static void workers_stop(void);

static void screen_shutdown(void) {
    workers_stop();
    g_has_screen = 0;
    WHBGfxShutdown();
    if (g_tv_img) MEMFreeToDefaultHeap(g_tv_img);
    if (g_drc_img) MEMFreeToDefaultHeap(g_drc_img);
    g_tv_img = g_drc_img = NULL;
}
#else
static void screen_init(void) {
    OSScreenInit();
    g_tv_size = OSScreenGetBufferSizeEx(SCREEN_TV);
    g_drc_size = OSScreenGetBufferSizeEx(SCREEN_DRC);
    screen_acquired(NULL);
    OSScreenEnableEx(SCREEN_TV, TRUE);
    OSScreenEnableEx(SCREEN_DRC, TRUE);
    ProcUIRegisterCallback(PROCUI_CALLBACK_ACQUIRE, screen_acquired, NULL, 100);
    ProcUIRegisterCallback(PROCUI_CALLBACK_RELEASE, screen_released, NULL, 100);
}

static void workers_stop(void);

static void screen_shutdown(void) {
    workers_stop();
    if (g_has_screen) {
        OSScreenShutdown();
        screen_released(NULL);
    }
}
#endif

// Find the buffer OSScreen will show next, so we can write the whole frame straight into
// memory. That's far faster than one OSScreenPutPixelEx call per pixel (about 1.3 million a
// frame). If the layout isn't what we expect, returns NULL and we use the slow, safe way.
static uint32_t *back_buffer(OSScreenID screen, void *base, uint32_t size, int rows, int width, int *pitch) {
    uint32_t half = size / 2;
    if (half % (uint32_t)(rows * 4)) return NULL;
    *pitch = (int)(half / (uint32_t)(rows * 4));
    if (*pitch < width || *pitch > width + 128) return NULL;      // e.g. a 1080p TV buffer
    uint32_t *h0 = (uint32_t *)base, *h1 = (uint32_t *)((uint8_t *)base + half);
    uint32_t before0 = h0[0], before1 = h1[0];
    const uint32_t mark = 0x13572468;
    OSScreenPutPixelEx(screen, 0, 0, mark);
    if (h0[0] == mark && h1[0] == before1) return h0;
    if (h1[0] == mark && h0[0] == before0) return h1;
    return NULL;
}

static void blit(OSScreenID screen, void *base, uint32_t size, const uint32_t *src, int w, int h) {
    int pitch;
    uint32_t *dst = back_buffer(screen, base, size, h, w, &pitch);
    if (dst) {
        for (int y = 0; y < h; y++) {
            uint32_t *d = dst + y * pitch;
            const uint32_t *sp = src + y * w;
            memcpy(d, sp, (size_t)w * 4);           // already the screen's pixel format
        }
        DCFlushRange(dst, (uint32_t)(pitch * h * 4));
    } else {
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++)
                OSScreenPutPixelEx(screen, x, y, src[y * w + x]);
        DCFlushRange(base, size);
    }
}

static unsigned now_ms(void) { return (unsigned)OSTicksToMilliseconds(OSGetTime()); }

// ---------------------------------------------------------------- drawing on three cores
// The Wii U has three CPU cores. Each frame is cut into bands of rows; every core takes the
// next free band, draws it, copies it to the TV picture and shrinks it into the GamePad
// picture. So all three cores work on every part of a frame at once.
#define BANDS     12
#define BAND_ROWS (UI_H / BANDS)          // 60: a multiple of 3, so a band shrinks to whole GamePad rows
#define WORKERS   2                       // plus the main thread
#define WORKER_STACK (64 * 1024)

static uint32_t *g_tv_dst, *g_pad_dst;    // this frame's back buffers (NULL: use the slow path)
static int g_tv_pitch, g_pad_pitch;
// Where this frame is drawn: straight into the TV's back buffer when its rows are exactly
// 1280 pixels apart (the usual 720p case: no copying at all, and that memory is the Wii U's
// fast MEM1), otherwise into g_canvas_px and copied over.
static Canvas g_draw;
static OSMutex g_band_lock, g_cache_lock;
static int g_band_next;
static OSThread g_worker[WORKERS];
static uint8_t *g_worker_stack[WORKERS];
static OSEvent g_worker_go[WORKERS], g_worker_done[WORKERS];
static volatile int g_workers, g_workers_quit;
static float g_t_render[WORKERS + 1], g_t_out[WORKERS + 1];

// Zero whole cache lines in [p, p + bytes) without reading them from memory first (dcbz).
// The pixels are about to be overwritten anyway, and not reading them halves the traffic.
static inline void fresh_lines(void *p, uint32_t bytes) {
    uintptr_t a = ((uintptr_t)p + 31) & ~(uintptr_t)31, end = ((uintptr_t)p + bytes) & ~(uintptr_t)31;
    for (; a < end; a += 32) __asm__ volatile("dcbz 0,%0" : : "r"(a) : "memory");
}

static void band_out(int b) {
    int y0 = b * BAND_ROWS, y1 = y0 + BAND_ROWS;
    if (g_tv_dst && g_draw.px != g_tv_dst) {
        for (int y = y0; y < y1; y++) {
            uint32_t *d = g_tv_dst + y * g_tv_pitch;
            fresh_lines(d, UI_W * 4);
            memcpy(d, g_canvas_px + y * UI_W, UI_W * 4);
        }
    }
    if (g_pad_dst) {
        int p0 = y0 * 2 / 3, p1 = y1 * 2 / 3;
        for (int y = p0; y < p1; y++) fresh_lines(g_pad_dst + y * g_pad_pitch, 854 * 4);
        gfx_downscale_rgbx(&g_draw, g_pad_dst, 854, g_pad_pitch, p0, p1);
        DCFlushRange(g_pad_dst + p0 * g_pad_pitch, (uint32_t)((p1 - p0) * g_pad_pitch * 4));
    }
    if (g_tv_dst)
        DCFlushRange(g_tv_dst + y0 * g_tv_pitch, (uint32_t)(BAND_ROWS * g_tv_pitch * 4));
}

// Take bands until none are left. `who` is 0 for the main thread, 1.. for the workers.
static void do_bands(int who) {
    float tr = 0, to = 0;
    for (;;) {
        OSLockMutex(&g_band_lock);
        int b = g_band_next < BANDS ? g_band_next++ : -1;
        OSUnlockMutex(&g_band_lock);
        if (b < 0) break;
        OSTime t0 = OSGetTime();
        Canvas band = { UI_W, (b + 1) * BAND_ROWS, g_draw.px, b * BAND_ROWS };
        ui_render(&band, &g_app);
        OSTime t1 = OSGetTime();
        band_out(b);
        tr += OSTicksToMicroseconds(t1 - t0) / 1000.0f;
        to += OSTicksToMicroseconds(OSGetTime() - t1) / 1000.0f;
    }
    g_t_render[who] = tr;
    g_t_out[who] = to;
}

static int worker_main(int argc, const char **argv) {
    int i = argc;
    (void)argv;
    for (;;) {
        OSWaitEvent(&g_worker_go[i]);
        if (g_workers_quit) break;
        do_bands(i + 1);
        OSSignalEvent(&g_worker_done[i]);
    }
    return 0;
}

static void lock_cache(void) { OSLockMutex(&g_cache_lock); }
static void unlock_cache(void) { OSUnlockMutex(&g_cache_lock); }

static void workers_start(void) {
    if (g_workers) return;
    OSInitMutex(&g_band_lock);
    OSInitMutex(&g_cache_lock);
    ui_lock = lock_cache;
    ui_unlock = unlock_cache;
    const OSThreadAttributes core[WORKERS] = { OS_THREAD_ATTRIB_AFFINITY_CPU0, OS_THREAD_ATTRIB_AFFINITY_CPU2 };
    g_workers_quit = 0;
    for (int i = 0; i < WORKERS; i++) {
        g_worker_stack[i] = (uint8_t *)MEMAllocFromDefaultHeapEx(WORKER_STACK, 16);
        if (!g_worker_stack[i]) break;
        OSInitEvent(&g_worker_go[i], FALSE, OS_EVENT_MODE_AUTO);
        OSInitEvent(&g_worker_done[i], FALSE, OS_EVENT_MODE_AUTO);
        if (!OSCreateThread(&g_worker[i], worker_main, i, NULL, g_worker_stack[i] + WORKER_STACK,
                            WORKER_STACK, 15, core[i])) {
            MEMFreeToDefaultHeap(g_worker_stack[i]);
            g_worker_stack[i] = NULL;
            break;
        }
        OSSetThreadName(&g_worker[i], i ? "SaveRelay draw 2" : "SaveRelay draw 0");
        OSResumeThread(&g_worker[i]);
        g_workers = i + 1;
    }
}

static void workers_stop(void) {
    if (!g_workers) return;
    g_workers_quit = 1;
    for (int i = 0; i < g_workers; i++) {
        OSSignalEvent(&g_worker_go[i]);
        int ret;
        OSJoinThread(&g_worker[i], &ret);
        MEMFreeToDefaultHeap(g_worker_stack[i]);
        g_worker_stack[i] = NULL;
    }
    g_workers = 0;
}

#ifdef SR_GPU
static void present(void) {
    if (!g_has_screen) return;   // in the background: the screen isn't ours right now
    OSTime t0 = OSGetTime();
    g_app.ms = now_ms();
    ui_prepare(&g_app);
    OSTime t1 = OSGetTime();
    // Draw into the plain TV buffer (or g_canvas_px if its rows aren't 1280 apart) and shrink
    // into the GamePad one. The GPU finished copying both out last frame (WHBGfxFinishRender
    // waits for it), so they're free to draw over.
    g_draw = g_canvas;
    g_tv_dst = NULL;
    if (g_tv_img_pitch == UI_W) g_draw.px = g_tv_img;
    else { g_tv_dst = g_tv_img; g_tv_pitch = g_tv_img_pitch; }
    // The GamePad gets the TV picture, shrunk by the GPU as it copies it out: free, instead of
    // the processor shrinking 1280x720 to 854x480 every frame.
    g_pad_dst = NULL;
    g_band_next = 0;
    int n = g_workers;
    for (int i = 0; i < WORKERS + 1; i++) g_t_render[i] = g_t_out[i] = 0;
    for (int i = 0; i < n; i++) OSSignalEvent(&g_worker_go[i]);
    do_bands(0);
    for (int i = 0; i < n; i++) OSWaitEvent(&g_worker_done[i]);
    OSTime t2 = OSGetTime();
    GX2Invalidate(GX2_INVALIDATE_MODE_CPU, g_tv_img, g_tv_cb.surface.imageSize);
    GX2Invalidate(GX2_INVALIDATE_MODE_CPU, g_drc_img, g_drc_cb.surface.imageSize);
    // Wait for the last frame to be on screen (in step with the TV), then hand this one over.
    WHBGfxBeginRender();
    WHBGfxBeginRenderTV();
    GX2CopyColorBufferToScanBuffer(&g_tv_cb, GX2_SCAN_TARGET_TV);
    WHBGfxBeginRenderDRC();
    GX2CopyColorBufferToScanBuffer(&g_tv_cb, GX2_SCAN_TARGET_DRC);
    WHBGfxFinishRender();
    g_app.frame++;
    float tr = 0, to = 0;
    for (int i = 0; i < WORKERS + 1; i++) { tr += g_t_render[i]; to += g_t_out[i]; }
    g_app.perf_prep = OSTicksToMicroseconds(t1 - t0) / 1000.0f;
    g_app.perf_draw = tr;
    g_app.perf_out = to + OSTicksToMicroseconds(OSGetTime() - t2) / 1000.0f;
    g_app.perf_cores = n + 1;
    // the time a frame takes, waiting for the TV included
    static OSTime last;
    g_app.perf_total = last ? OSTicksToMicroseconds(OSGetTime() - last) / 1000.0f
                            : OSTicksToMicroseconds(OSGetTime() - t0) / 1000.0f;
    last = OSGetTime();
}
#else
static void present(void) {
    if (!g_has_screen) return;   // in the background: the screen isn't ours right now
    OSTime t0 = OSGetTime();
    g_app.ms = now_ms();
    ui_prepare(&g_app);
    OSTime t1 = OSGetTime();
    g_tv_dst = back_buffer(SCREEN_TV, g_tv_buf, g_tv_size, UI_H, UI_W, &g_tv_pitch);
    g_pad_dst = back_buffer(SCREEN_DRC, g_drc_buf, g_drc_size, 480, 854, &g_pad_pitch);
    g_draw = g_canvas;
    if (g_tv_dst && g_tv_pitch == UI_W && !((uintptr_t)g_tv_dst & 31)) g_draw.px = g_tv_dst;
    g_band_next = 0;
    int n = g_workers;
    for (int i = 0; i < WORKERS + 1; i++) g_t_render[i] = g_t_out[i] = 0;
    for (int i = 0; i < n; i++) OSSignalEvent(&g_worker_go[i]);
    do_bands(0);
    for (int i = 0; i < n; i++) OSWaitEvent(&g_worker_done[i]);
    // a screen we couldn't write straight into (unusual TV modes): the slow way
    if (!g_tv_dst) blit(SCREEN_TV, g_tv_buf, g_tv_size, g_canvas_px, UI_W, UI_H);
    if (!g_pad_dst) {
        gfx_downscale(&g_draw, &g_drc);
        blit(SCREEN_DRC, g_drc_buf, g_drc_size, g_drc_px, 854, 480);
    }
    OSScreenFlipBuffersEx(SCREEN_TV);
    OSScreenFlipBuffersEx(SCREEN_DRC);
    g_app.frame++;
    float tr = 0, to = 0;
    for (int i = 0; i < WORKERS + 1; i++) { tr += g_t_render[i]; to += g_t_out[i]; }
    g_app.perf_prep = OSTicksToMicroseconds(t1 - t0) / 1000.0f;
    g_app.perf_draw = tr;
    g_app.perf_out = to;
    g_app.perf_cores = n + 1;
    g_app.perf_total = OSTicksToMicroseconds(OSGetTime() - t0) / 1000.0f;
}
#endif


static void read_input(uint32_t *trig, uint32_t *hold);

// Keep the loading animation moving while we wait on the network. Also notice HOME:
// the app can't leave mid-transfer (the save would be cut off half-written), so say so
// on screen instead of looking frozen.
static void net_tick(void) {
    static OSTime last = 0;
    OSTime now = OSGetTime();
    if (g_app.view == VIEW_BUSY && OSTicksToMilliseconds(now - last) >= 16) {   // up to 60 fps
        last = now;
        uint32_t trig, hold;
        read_input(&trig, &hold);
        if ((trig & VPAD_BUTTON_HOME) && !strstr(g_app.busy_text, "HOME")) {
            size_t n = strlen(g_app.busy_text);
            snprintf(g_app.busy_text + n, sizeof(g_app.busy_text) - n, " (HOME works when this finishes)");
        }
        present();
    }
}

static void busy(const char *text, int progress) {
    g_app.view = VIEW_BUSY;
    snprintf(g_app.busy_text, sizeof(g_app.busy_text), "%s", text);
    g_app.busy_progress = progress;
    present();
}

static void message(int ok, const char *title, const char *body) {
    g_app.view = VIEW_MESSAGE;
    g_app.msg_ok = ok;
    g_app.msg_start = now_ms();
    snprintf(g_app.msg_title, sizeof(g_app.msg_title), "%s", title);
    snprintf(g_app.msg_body, sizeof(g_app.msg_body), "%s", body);
}

static void toast(int ok, const char *text) {
    snprintf(g_app.toast, sizeof(g_app.toast), "%s", text);
    g_app.toast_ok = ok;
    g_app.toast_start = now_ms();
}

// ---------------------------------------------------------------- input
// GamePad plus Wii U Pro Controllers / Classic Controllers, so it works from the couch too.

static uint32_t map_pro(uint32_t b) {
    uint32_t v = 0;
    if (b & WPAD_PRO_BUTTON_A) v |= VPAD_BUTTON_A;
    if (b & WPAD_PRO_BUTTON_B) v |= VPAD_BUTTON_B;
    if (b & WPAD_PRO_BUTTON_X) v |= VPAD_BUTTON_X;
    if (b & WPAD_PRO_BUTTON_Y) v |= VPAD_BUTTON_Y;
    if (b & WPAD_PRO_BUTTON_UP) v |= VPAD_BUTTON_UP;
    if (b & WPAD_PRO_BUTTON_DOWN) v |= VPAD_BUTTON_DOWN;
    if (b & WPAD_PRO_BUTTON_LEFT) v |= VPAD_BUTTON_LEFT;
    if (b & WPAD_PRO_BUTTON_RIGHT) v |= VPAD_BUTTON_RIGHT;
    if (b & WPAD_PRO_BUTTON_PLUS) v |= VPAD_BUTTON_PLUS;
    if (b & WPAD_PRO_BUTTON_MINUS) v |= VPAD_BUTTON_MINUS;
    if (b & WPAD_PRO_BUTTON_HOME) v |= VPAD_BUTTON_HOME;
    if (b & WPAD_PRO_TRIGGER_L) v |= VPAD_BUTTON_L;
    if (b & WPAD_PRO_TRIGGER_R) v |= VPAD_BUTTON_R;
    if (b & WPAD_PRO_TRIGGER_ZR) v |= VPAD_BUTTON_ZR;
    return v;
}

static uint32_t map_classic(uint32_t b) {
    uint32_t v = 0;
    if (b & WPAD_CLASSIC_BUTTON_A) v |= VPAD_BUTTON_A;
    if (b & WPAD_CLASSIC_BUTTON_B) v |= VPAD_BUTTON_B;
    if (b & WPAD_CLASSIC_BUTTON_X) v |= VPAD_BUTTON_X;
    if (b & WPAD_CLASSIC_BUTTON_Y) v |= VPAD_BUTTON_Y;
    if (b & WPAD_CLASSIC_BUTTON_UP) v |= VPAD_BUTTON_UP;
    if (b & WPAD_CLASSIC_BUTTON_DOWN) v |= VPAD_BUTTON_DOWN;
    if (b & WPAD_CLASSIC_BUTTON_LEFT) v |= VPAD_BUTTON_LEFT;
    if (b & WPAD_CLASSIC_BUTTON_RIGHT) v |= VPAD_BUTTON_RIGHT;
    if (b & WPAD_CLASSIC_BUTTON_PLUS) v |= VPAD_BUTTON_PLUS;
    if (b & WPAD_CLASSIC_BUTTON_MINUS) v |= VPAD_BUTTON_MINUS;
    if (b & WPAD_CLASSIC_BUTTON_HOME) v |= VPAD_BUTTON_HOME;
    if (b & WPAD_CLASSIC_BUTTON_L) v |= VPAD_BUTTON_L;
    if (b & WPAD_CLASSIC_BUTTON_R) v |= VPAD_BUTTON_R;
    if (b & WPAD_CLASSIC_BUTTON_ZR) v |= VPAD_BUTTON_ZR;
    return v;
}

// Reads every controller and returns (trigger, hold) in GamePad button bits.
static void read_input(uint32_t *trig, uint32_t *hold) {
    *trig = *hold = 0;
    VPADStatus vs;
    VPADReadError err;
    if (VPADRead(VPAD_CHAN_0, &vs, 1, &err) > 0 && err == VPAD_READ_SUCCESS) {
        *trig |= vs.trigger;
        *hold |= vs.hold;
    }
    for (int ch = 0; ch < 4; ch++) {
        KPADStatus ks;
        KPADError kerr = KPAD_ERROR_OK;
        memset(&ks, 0, sizeof(ks));
        if (KPADReadEx((KPADChan)ch, &ks, 1, &kerr) <= 0 || kerr != KPAD_ERROR_OK) continue;
        if (ks.extensionType == WPAD_EXT_PRO_CONTROLLER) {
            *trig |= map_pro(ks.pro.trigger);
            *hold |= map_pro(ks.pro.hold);
        } else if (ks.extensionType == WPAD_EXT_CLASSIC) {
            *trig |= map_classic(ks.classic.trigger);
            *hold |= map_classic(ks.classic.hold);
        }
    }
}

// ---------------------------------------------------------------- config

static void config_load(void) {
    g_app.hub_addr[0] = 0;
    FILE *f = fopen(CONFIG_PATH, "r");
    if (!f) return;
    char line[128];
    while (fgets(line, sizeof(line), f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (!strncmp(line, "server=", 7)) snprintf(g_app.hub_addr, sizeof(g_app.hub_addr), "%s", line + 7);
        if (!strncmp(line, "device=", 7) && line[7]) snprintf(g_device_name, sizeof(g_device_name), "%s", line + 7);
        if (!strncmp(line, "autobackup=", 11)) g_autobackup = line[11] != '0';
    }
    fclose(f);
}

// The theme picked on this Wii U: one line like the hub's /api/themes, in theme.txt.
#define THEME_PATH SD_DIR "/theme.txt"

static void theme_load(void) {
    FILE *f = fopen(THEME_PATH, "r");
    if (!f) return;
    char line[400];
    UiTheme t;
    if (fgets(line, sizeof(line), f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (ui_theme_parse(&t, line) == 0) ui_theme_use(&t);
    }
    fclose(f);
}

static void theme_save(const UiTheme *t) {
    mkdirs(SD_DIR);
    if (!strcmp(t->name, "SaveRelay") && t->accent == 0x5B8CFF) { remove(THEME_PATH); return; }
    FILE *f = fopen(THEME_PATH, "w");
    if (!f) return;
    static const char *pats[] = { "none", "dots", "grid", "scanlines", "stars", "diagonal" };
    fprintf(f, "T\tmine\t%s\t%s\t%06x\t%06x\t%06x\t%06x\t%06x\t%06x\t%06x\t%06x\t%06x\t%s\t%s\t%s\n",
            t->name, t->author, (unsigned)t->bg, (unsigned)t->surface, (unsigned)t->surface2, (unsigned)t->border,
            (unsigned)t->text, (unsigned)t->muted, (unsigned)t->faint, (unsigned)t->accent, (unsigned)t->accent2,
            pats[t->pattern], t->radius_pct < 60 ? "sharp" : t->radius_pct > 120 ? "round" : "normal",
            UI_EFFECTS[t->effect >= 0 && t->effect < FX_COUNT ? t->effect : 0]);
    fclose(f);
}

// "Seasons & holidays" follows the calendar: the hub says which holiday or season it is today.
#define AUTO_THEME "Seasons & holidays"
static void theme_auto_sync(void) {
    if (strcmp(g_theme.name, AUTO_THEME)) return;
    HttpResult r;
    if (http_get(g_app.hub_addr, "/api/themes", &r) == 0 && r.body.data) {
        const char *p = (const char *)r.body.data;
        while (*p) {
            const char *end = strchr(p, '\n');
            size_t len = end ? (size_t)(end - p) : strlen(p);
            char line[400];
            if (len >= sizeof(line)) len = sizeof(line) - 1;
            memcpy(line, p, len); line[len] = 0;
            UiTheme t;
            if (ui_theme_parse(&t, line) == 0 && !strcmp(t.name, AUTO_THEME)) {
                if (t.bg != g_theme.bg || t.accent != g_theme.accent || t.effect != g_theme.effect || strcmp(t.author, g_theme.author)) {
                    ui_theme_use(&t);
                    theme_save(&t);
                }
                break;
            }
            if (!end) break;
            p = end + 1;
        }
    }
    http_result_free(&r);
}

// Your background picture, from the hub's Themes page. Kept on the SD card as the hub sent it:
// a line "BG <tag> <dim> 1280 720" and then the pixels (RGB). The tag says which picture and dim,
// so the hub only sends it again when it changed.
#define BG_PATH SD_DIR "/background.bin"
static char g_bg_tag[48];

static int background_use(const uint8_t *data, size_t len) {
    const char *nl = memchr(data, '\n', len < 120 ? len : 120);
    char tag[48];
    int dim, w, h;
    if (!nl || len < 3 || memcmp(data, "BG ", 3) || sscanf((const char *)data + 3, "%47s %d %d %d", tag, &dim, &w, &h) != 4) return -1;
    size_t off = (size_t)(nl + 1 - (const char *)data);
    if (w != UI_W || h != UI_H || len - off != (size_t)UI_W * UI_H * 3) return -1;
    ui_set_picture(data + off, dim);
    snprintf(g_bg_tag, sizeof(g_bg_tag), "%s", tag);
    return 0;
}

static void background_load(void) {
    FILE *f = fopen(BG_PATH, "rb");
    if (!f) return;
    size_t cap = (size_t)UI_W * UI_H * 3 + 128, len;
    uint8_t *buf = malloc(cap);
    if (buf) {
        len = fread(buf, 1, cap, f);
        background_use(buf, len);
        free(buf);
    }
    fclose(f);
}

static void background_sync(void) {
    HttpResult r;
    char path[200], dev[100], tag[100];
    url_encode(g_device_name, dev, sizeof(dev));
    url_encode(g_bg_tag, tag, sizeof(tag));
    snprintf(path, sizeof(path), "/api/background?device=%s&have=%s", dev, tag);
    if (http_get(g_app.hub_addr, path, &r) == 0 && r.status == 200 && r.body.data) {
        const uint8_t *d = r.body.data;
        if (r.body.len >= 4 && !memcmp(d, "NONE", 4)) {
            if (g_bg_tag[0]) { g_bg_tag[0] = 0; ui_set_picture(NULL, 0); remove(BG_PATH); }
        } else if (r.body.len > 3 && !memcmp(d, "BG ", 3) && background_use(d, r.body.len) == 0) {
            mkdirs(SD_DIR);
            FILE *f = fopen(BG_PATH, "wb");
            if (f) { fwrite(d, 1, r.body.len, f); fclose(f); }
        }
    }
    http_result_free(&r);
}

// Themes: the hub sends every theme as one line each.
static void open_themes(void) {
    HttpResult r;
    g_app.th_count = 0;
    if (g_app.hub_state == HUB_ONLINE && http_get(g_app.hub_addr, "/api/themes", &r) == 0 && r.body.data) {
        const char *p = (const char *)r.body.data;
        while (*p && g_app.th_count < TH_MAX) {
            const char *end = strchr(p, '\n');
            size_t len = end ? (size_t)(end - p) : strlen(p);
            char line[400];
            if (len >= sizeof(line)) len = sizeof(line) - 1;
            memcpy(line, p, len); line[len] = 0;
            if (ui_theme_parse(&g_app.th[g_app.th_count], line) == 0) {
                if (!strcmp(g_app.th[g_app.th_count].name, g_theme.name)) g_app.th_sel = g_app.th_count;
                g_app.th_count++;
            }
            if (!end) break;
            p = end + 1;
        }
    }
    http_result_free(&r);
    if (g_app.th_sel >= g_app.th_count) g_app.th_sel = 0;
    g_app.th_scroll = g_app.th_sel / 3 > 0 ? g_app.th_sel / 3 - (g_app.th_sel / 3 > 0) : 0;
    g_app.view = VIEW_THEMES;
}

static void config_save(void) {
    mkdirs(SD_DIR);
    FILE *f = fopen(CONFIG_PATH, "w");
    if (!f) return;
    fprintf(f, "# SaveRelay settings (shared by the app and the auto-backup plugin)\nserver=%s\ndevice=%s\n"
               "# set to 0 to stop the plugin backing up saves after you play\nautobackup=%d\n",
            g_app.hub_addr, g_device_name, g_autobackup);
    fclose(f);
}

// "192.168.1.20:8642" <-> "1921680010208642"
static void addr_to_digits(const char *addr, char *d) {
    int a = 192, b = 168, c = 1, e = 2, port = 8642;
    if (addr[0]) sscanf(addr, "%d.%d.%d.%d:%d", &a, &b, &c, &e, &port);
    snprintf(d, 17, "%03d%03d%03d%03d%04d", a % 1000, b % 1000, c % 1000, e % 1000, port % 10000);
}

static void digits_to_addr(const char *d, char *addr, size_t sz) {
    int v[4], port;
    for (int i = 0; i < 4; i++) v[i] = (d[i * 3] - '0') * 100 + (d[i * 3 + 1] - '0') * 10 + (d[i * 3 + 2] - '0');
    port = atoi(d + 12);
    snprintf(addr, sz, "%d.%d.%d.%d:%d", v[0] > 255 ? 255 : v[0], v[1] > 255 ? 255 : v[1],
             v[2] > 255 ? 255 : v[2], v[3] > 255 ? 255 : v[3], port);
}

// ---------------------------------------------------------------- icons

// meta/iconTex.tga is a 128x128 uncompressed 32-bit TGA. Keep it at full size for the tiles,
// plus a 64x64 copy for working out colours.
static void load_icon(Game *g) {
    g->icon_loaded = 1;
    char p[300];
    snprintf(p, sizeof(p), "%s/meta/iconTex.tga", g->path);
    FILE *f = fopen(p, "rb");
    if (!f) return;
    uint8_t hdr[18];
    if (fread(hdr, 1, 18, f) != 18 || hdr[2] != 2 || hdr[16] != 32) { fclose(f); return; }
    int w = hdr[12] | hdr[13] << 8, h = hdr[14] | hdr[15] << 8;
    int top_down = hdr[17] & 0x20;
    if (w != 128 || h != 128) { fclose(f); return; }
    fseek(f, 18 + hdr[0], SEEK_SET);
    uint8_t *pix = malloc(128 * 128 * 4);
    if (!pix) { fclose(f); return; }
    if (fread(pix, 1, 128 * 128 * 4, f) != 128 * 128 * 4) { free(pix); fclose(f); return; }
    fclose(f);
    g->icon = malloc(64 * 64 * 4);
    if (!g->icon) { free(pix); return; }
    g->icon_hi = malloc(128 * 128 * 4);   // full size, so the tiles stay sharp
    if (g->icon_hi)
        for (int y = 0; y < 128; y++) {
            const uint8_t *row = pix + (top_down ? y : 127 - y) * 128 * 4;
            for (int x = 0; x < 128; x++)
                g->icon_hi[y * 128 + x] = (unsigned)row[x * 4 + 2] << 16 | (unsigned)row[x * 4 + 1] << 8 | row[x * 4];
        }
    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 64; x++) {
            unsigned r = 0, gg = 0, b = 0;
            for (int j = 0; j < 2; j++)
                for (int i = 0; i < 2; i++) {
                    int sy = y * 2 + j;
                    if (!top_down) sy = 127 - sy;
                    uint8_t *px = pix + (sy * 128 + x * 2 + i) * 4;  // BGRA
                    b += px[0]; gg += px[1]; r += px[2];
                }
            g->icon[y * 64 + x] = ((r / 4) << 16) | ((gg / 4) << 8) | (b / 4);
        }
    free(pix);
}

// ---------------------------------------------------------------- data

static void refresh_hub(void) {
    if (!g_app.hub_addr[0]) { g_app.hub_state = HUB_NOT_SET; return; }
    g_app.hub_state = HUB_CHECKING;
    HttpResult r;
    char path[200], dev[100];
    url_encode(g_device_name, dev, sizeof(dev));
    snprintf(path, sizeof(path), "/api/hello?device=%s&platforms=wiiu&label=Wii%%20U", dev);
    if (http_get(g_app.hub_addr, path, &r) != 0) {
        http_result_free(&r);
        g_app.hub_state = HUB_OFFLINE;
        return;
    }
    http_result_free(&r);
    snprintf(path, sizeof(path), "/api/list/wiiu?device=%s", dev);
    if (http_get(g_app.hub_addr, path, &r) == 0) {
        saves_apply_hub_list(g_games, g_app.count, (const char *)r.body.data);
        g_app.hub_state = HUB_ONLINE;
    } else {
        g_app.hub_state = HUB_OFFLINE;
    }
    http_result_free(&r);
    if (g_app.hub_state == HUB_ONLINE) { background_sync(); theme_auto_sync(); }
}

static void scan_all(void) {
    static int cache_ready = 0;
    if (!cache_ready) { saves_cache_open(SD_DIR "/fingerprints.txt"); cache_ready = 1; }
    ui_forget_icons();
    for (int i = 0; i < g_app.count; i++) { free(g_games[i].icon); free(g_games[i].icon_hi); }
    int count = 0;
    saves_scan(MLC_SAVES, "NAND", g_games, &count, MAX_GAMES);
    if (g_usb_mounted) saves_scan(USB_SAVES, "USB", g_games, &count, MAX_GAMES);
    saves_sort(g_games, count);
    g_app.count = count;
    for (int i = 0; i < count; i++) {
        char t[120];
        snprintf(t, sizeof(t), "Reading saves... (%d of %d)", i + 1, count);
        if (i % 4 == 0) busy(t, count ? (i * 100 / count) : -1);
        saves_refresh_local(&g_games[i]);
        load_icon(&g_games[i]);
    }
    saves_cache_save();
    if (g_app.sel >= count) g_app.sel = count ? count - 1 : 0;
}

static void remount(const char *path) {
    // Unmount + mount flushes pending writes to NAND/USB.
    if (!strncmp(path, "storage_usb01", 13)) {
        Mocha_UnmountFS("storage_usb01");
        Mocha_MountFS("storage_usb01", NULL, "/vol/storage_usb01");
    } else {
        Mocha_UnmountFS("storage_mlc01");
        Mocha_MountFS("storage_mlc01", NULL, "/vol/storage_mlc01");
    }
}

// ---------------------------------------------------------------- actions

static void no_save_yet(const Game *g) {
    char m[300];
    snprintf(m, sizeof(m), "%.60s made a save folder on this Wii U, but there's nothing in it yet.\n"
             "Play it and save once, then try again.", g->name);
    message(0, "No save yet", m);
}

static void do_upload(Game *g, const char *target, int force) {
    if (g->local_empty) { no_save_yet(g); return; }
    busy("Packing your save...", 10);
    Buffer b = {0};
    if (saves_pack(g, &b) < 0) {
        char m[300];
        snprintf(m, sizeof(m), "Couldn't read the save folder.\n%s", tar_error());
        buf_free(&b);
        message(0, "Upload failed", m);
        return;
    }
    busy("Uploading to the hub...", 50);
    char name_enc[200], dev_enc[100], path[512];
    url_encode(g->name, name_enc, sizeof(name_enc));
    url_encode(g_device_name, dev_enc, sizeof(dev_enc));
    char tgt_enc[100] = "";
    url_encode(target ? target : "", tgt_enc, sizeof(tgt_enc));
    snprintf(path, sizeof(path), "/api/save/wiiu/%s?name=%s&device=%s&target=%s%s", saves_hub_id(g), name_enc, dev_enc,
             tgt_enc, force ? "&force=1" : "");
    HttpResult r;
    int rc = http_post(g_app.hub_addr, path, b.data, b.len, "application/x-tar", &r);
    buf_free(&b);
    if (rc != 0 && r.status == 409) {
        // Another device uploaded since this Wii U last synced. Ask before going ahead.
        int ver = 0;
        long when = 0;
        char who[41] = "another device";
        sscanf((const char *)r.body.data, "ERR CONFLICT|%d|%40[^|]|%ld", &ver, who, &when);
        http_result_free(&r);
        char ago[40];
        ui_format_ago(g_app.now, when, ago, sizeof(ago));
        snprintf(g_retry_target, sizeof(g_retry_target), "%s", target ? target : "");
        snprintf(g_app.dlg_title, sizeof(g_app.dlg_title), "Both changed");
        snprintf(g_app.dlg_body, sizeof(g_app.dlg_body),
                 "%s uploaded a different %.50s save (v%d, %s) since this Wii U last synced.\n"
                 "Keep this Wii U's save? The other one stays on the hub - you can get it back with R (History).\n"
                 "Not sure? Open the hub on your PC to compare both and pick one.",
                 who, g->name, ver, ago);
        snprintf(g_app.dlg_ok, sizeof(g_app.dlg_ok), "Keep this one");
        g_app.pending = ACT_FORCE_UPLOAD;
        g_app.view = VIEW_CONFIRM;
        return;
    }
    if (rc != 0) {
        message(0, "Upload failed", r.error);
        http_result_free(&r);
        return;
    }
    http_result_free(&r);
    busy("Updating...", 90);
    refresh_hub();
    g_app.view = VIEW_LIST;
    char t[160];
    if (target && target[0]) snprintf(t, sizeof(t), "Sent %.50s to %.40s", g->name, g_app.dest_label[g_app.dest_sel]);
    else snprintf(t, sizeof(t), "Uploaded %.60s", g->name);
    toast(1, t);
}

// "+": upload every save that isn't on the hub yet or has changed since.
static int count_unsynced(void) {
    int n = 0;
    for (int i = 0; i < g_app.count; i++) {
        SyncState s = ui_sync_state(&g_games[i]);
        if ((s == ST_LOCAL_ONLY || s == ST_LOCAL_NEWER) && !g_games[i].local_empty) n++;
    }
    return n;
}

static void do_backup_all(void) {
    int total = count_unsynced(), done = 0, failed = 0;
    char dev_enc[100];
    url_encode(g_device_name, dev_enc, sizeof(dev_enc));
    for (int i = 0; i < g_app.count; i++) {
        Game *g = &g_games[i];
        SyncState s = ui_sync_state(g);
        if (s != ST_LOCAL_ONLY && s != ST_LOCAL_NEWER) continue;
        if (g->local_empty) continue;        // nothing saved in it yet
        char t[120];
        snprintf(t, sizeof(t), "Backing up %.50s...", g->name);
        busy(t, total ? done * 100 / total : -1);
        Buffer b = {0};
        if (saves_pack(g, &b) < 0) { buf_free(&b); failed++; continue; }
        char name_enc[200], path[512];
        url_encode(g->name, name_enc, sizeof(name_enc));
        snprintf(path, sizeof(path), "/api/save/wiiu/%s?name=%s&device=%s", saves_hub_id(g), name_enc, dev_enc);
        HttpResult r;
        if (http_post(g_app.hub_addr, path, b.data, b.len, "application/x-tar", &r) == 0) done++;
        else failed++;
        http_result_free(&r);
        buf_free(&b);
    }
    busy("Updating...", 100);
    refresh_hub();
    char m[200];
    if (failed) {
        snprintf(m, sizeof(m), "%d saves backed up, %d failed. Check that the hub is still running and try again.", done, failed);
        message(0, "Some saves didn't upload", m);
    } else {
        snprintf(m, sizeof(m), "%d save%s backed up to the hub.", done, done == 1 ? "" : "s");
        message(1, "All backed up", m);
    }
}

// Ask the hub where this save could go and show the "Send to" picker.
static void open_sendto(void) {
    g_app.dest_count = 1;
    g_app.dest_sel = 0;
    snprintf(g_app.dest_id[0], sizeof(g_app.dest_id[0]), "%s", "");
    snprintf(g_app.dest_label[0], sizeof(g_app.dest_label[0]), "%s", "Keep on the hub");
    snprintf(g_app.dest_kind[0], sizeof(g_app.dest_kind[0]), "%s", "hub");
    char path[200], dev[100];
    url_encode(g_device_name, dev, sizeof(dev));
    snprintf(path, sizeof(path), "/api/devices?platform=wiiu&exclude=%s", dev);
    HttpResult r;
    if (http_get(g_app.hub_addr, path, &r) == 0) {
        char *line = (char *)r.body.data;
        while (line && *line && g_app.dest_count < 8) {
            char *nl = strchr(line, '\n');
            if (nl) *nl = 0;
            // name|label|last_seen|kind
            char *f[4] = {0};
            int nf = 0;
            char *s = line;
            while (nf < 4) {
                f[nf++] = s;
                char *bar = strchr(s, '|');
                if (!bar) break;
                *bar = 0;
                s = bar + 1;
            }
            if (nf == 4) {
                int i = g_app.dest_count++;
                snprintf(g_app.dest_id[i], sizeof(g_app.dest_id[i]), "%s", f[0]);
                snprintf(g_app.dest_label[i], sizeof(g_app.dest_label[i]), "%s", f[1]);
                snprintf(g_app.dest_kind[i], sizeof(g_app.dest_kind[i]), "%s", !strcmp(f[3], "pc") ? "pc" : "device");
            }
            line = nl ? nl + 1 : NULL;
        }
    }
    http_result_free(&r);
    if (g_app.dest_count > 1) g_app.dest_sel = 1;   // most likely you want to send it somewhere
    g_app.view = VIEW_SENDTO;
}

static void do_download(Game *g, int version) {
    busy("Downloading from the hub...", 15);
    char path[256];
    char dev[100];
    url_encode(g_device_name, dev, sizeof(dev));
    if (version > 0) snprintf(path, sizeof(path), "/api/save/wiiu/%s/%d?device=%s", saves_hub_id(g), version, dev);
    else snprintf(path, sizeof(path), "/api/save/wiiu/%s?device=%s", saves_hub_id(g), dev);
    HttpResult r;
    if (http_get(g_app.hub_addr, path, &r) != 0) {
        message(0, "Download failed", r.error);
        http_result_free(&r);
        return;
    }

    busy("Backing up your current save...", 45);
    char backup[300];
    if (saves_backup(g, BACKUP_DIR, backup, sizeof(backup)) != 0) {
        http_result_free(&r);
        message(0, "Download stopped",
                "Couldn't back up your current save to the SD card, so nothing was changed. "
                "Check that the SD card is inserted and not full.");
        return;
    }

    busy("Writing the save...", 75);
    char account[16];
    int n = saves_restore(g, r.body.data, r.body.len, account, sizeof(account));
    remount(g->path);
    // Make sure it really landed: read every file back and compare.
    int bad = n < 0 ? 0 : saves_verify(g, r.body.data, r.body.len);
    http_result_free(&r);
    if (bad != 0 && n >= 0) {
        char m[400];
        snprintf(m, sizeof(m), "%d file(s) didn't read back correctly after writing. Try the download again.\n"
                 "Your old save is backed up at %s", bad < 0 ? 0 : bad, backup + strlen("fs:/vol/external01/"));
        message(0, "Download didn't stick", m);
        return;
    }
    if (n < 0) {
        char m[400];
        snprintf(m, sizeof(m), "Something went wrong while writing: %s\n"
                 "Your old save is backed up at %s", tar_error(), backup + strlen("fs:/vol/external01/"));
        message(0, "Download failed", m);
        return;
    }
    saves_refresh_local(g);
    refresh_hub();
    char m[400];
    snprintf(m, sizeof(m), "%.60s is ready to play. All %d files were checked after writing%s%s%s. "
             "Your old save was backed up to the SD card.", g->name, n,
             account[0] ? " (user folder " : "", account[0] ? account : "", account[0] ? ")" : "");
    message(1, "Save downloaded", m);
}

static void ask(Action act) {
    Game *g = &g_games[g_app.sel];
    char ago[40];
    if (act == ACT_UPLOAD) {
        snprintf(g_app.dlg_title, sizeof(g_app.dlg_title), "Upload save?");
        if (g->hub_version) {
            ui_format_ago(g_app.now, g->hub_time, ago, sizeof(ago));
            snprintf(g_app.dlg_body, sizeof(g_app.dlg_body),
                     "Send the %.60s save from this Wii U to the hub. It becomes version %d. "
                     "The hub keeps older versions too, so the one from %s (%s) isn't lost.",
                     g->name, g->hub_version + 1, g->hub_device, ago);
        } else {
            snprintf(g_app.dlg_body, sizeof(g_app.dlg_body),
                     "Send the %.60s save from this Wii U to the hub so your other devices can use it.", g->name);
        }
        snprintf(g_app.dlg_ok, sizeof(g_app.dlg_ok), "Upload");
    } else {
        // Show both saves side by side so it's easy to pick the right one.
        char mine[40];
        ui_format_ago(g_app.now, g->hub_time, ago, sizeof(ago));
        ui_format_ago(g_app.now, g->local_time, mine, sizeof(mine));
        int conflict = ui_sync_state(g) == ST_CONFLICT;
        snprintf(g_app.dlg_title, sizeof(g_app.dlg_title), conflict ? "Both saves changed" : "Download save?");
        snprintf(g_app.dlg_body, sizeof(g_app.dlg_body),
                 "%s\n\nFrom %s:  saved %s  (v%d)\nThis Wii U:  saved %s\n\n"
                 "Your current save is backed up to the SD card first.%s",
                 conflict ? "You played on this Wii U and on another device since you last synced. "
                            "Download replaces this Wii U's progress with the other one."
                          : "Replace the save on this Wii U with the newer one from the hub.",
                 g->hub_device, ago, g->hub_version, g->local_time ? mine : "never",
                 conflict ? " To keep this Wii U's save instead, press B, then Y to upload it." : "");
        snprintf(g_app.dlg_ok, sizeof(g_app.dlg_ok), "Download");
    }
    g_app.pending = act;
    g_app.pending_version = 0;
    g_app.view = VIEW_CONFIRM;
}

static void open_history(Game *g) {
    g_app.hist_count = 0;
    g_app.hist_sel = 0;
    char path[200];
    snprintf(path, sizeof(path), "/api/history/wiiu/%s", saves_hub_id(g));
    HttpResult r;
    if (http_get(g_app.hub_addr, path, &r) == 0) {
        char *line = (char *)r.body.data;
        while (line && *line && g_app.hist_count < 12) {
            char *nl = strchr(line, '\n');
            if (nl) *nl = 0;
            int id = 0;
            long t = 0, size = 0;
            char dev[41] = "", label[61] = "";
            int n = sscanf(line, "%d|%ld|%40[^|]|%ld|%60[^\n]", &id, &t, dev, &size, label);
            if (n >= 2) {
                int i = g_app.hist_count++;
                g_app.hist_id[i] = id;
                g_app.hist_time[i] = t;
                snprintf(g_app.hist_dev[i], sizeof(g_app.hist_dev[i]), "%s", dev);
                snprintf(g_app.hist_label[i], sizeof(g_app.hist_label[i]), "%s", n >= 5 ? label : "");
            }
            line = nl ? nl + 1 : NULL;
        }
    }
    http_result_free(&r);
    g_app.view = VIEW_HISTORY;
}

// ---------------------------------------------------------------- updates
// The hub checks GitHub for new releases; the Wii U downloads them from the hub.

static char g_update_version[40];

// What's new: the hub turns SaveRelay's changelog into a few simple lines for us.
static void open_whatsnew(void) {
    HttpResult r;
    g_app.wn_count = 0;
    if (g_app.hub_state == HUB_ONLINE && http_get(g_app.hub_addr, "/api/whats-new?limit=8", &r) == 0 && r.body.data)
        ui_whatsnew_parse(&g_app, (const char *)r.body.data);
    http_result_free(&r);
    g_app.wn_sel = 0;
    g_app.wn_scroll = 0;
    g_app.view = VIEW_WHATSNEW;
}

static void check_for_update(void) {
    g_update_version[0] = 0;
    if (g_app.hub_state != HUB_ONLINE) return;
    char path[160];
    snprintf(path, sizeof(path), "/api/update?target=wiiu&have=%s", APP_VERSION + 1);   // skip the 'v'
    HttpResult r;
    if (http_get(g_app.hub_addr, path, &r) == 0 && !strncmp((const char *)r.body.data, "UPDATE ", 7)) {
        sscanf((const char *)r.body.data + 7, "%39[^|\n]", g_update_version);
    }
    http_result_free(&r);
    if (!g_update_version[0]) return;
    snprintf(g_app.dlg_title, sizeof(g_app.dlg_title), "Update available");
    snprintf(g_app.dlg_body, sizeof(g_app.dlg_body),
             "SaveRelay %s is out (you have %s). Download it now? It takes a few seconds, then you reopen SaveRelay.",
             g_update_version, APP_VERSION + 1);
    snprintf(g_app.dlg_ok, sizeof(g_app.dlg_ok), "Update");
    g_app.pending = ACT_UPDATE;
    g_app.view = VIEW_CONFIRM;
}

static int file_exists(const char *p) {
    struct stat st;
    return stat(p, &st) == 0;
}

// Write next to the old file first, then swap, so a failed download never breaks the app.
// Write a file safely: download next to it, then swap it in. Returns 0 when the new file
// is in place, 1 when it's saved as "<dest>.new" but the old one couldn't be moved yet
// (SaveRelay can't replace its own .wuhb while it's running - the plugin swaps it in
// at the next startup), and -1 when nothing could be written.
static int replace_file(const char *dest, const uint8_t *data, size_t len) {
    char tmp[300], old[300];
    snprintf(tmp, sizeof(tmp), "%s.new", dest);
    snprintf(old, sizeof(old), "%s.old", dest);
    FILE *f = fopen(tmp, "wb");
    if (!f) return -1;
    size_t w = fwrite(data, 1, len, f);
    if (fclose(f) != 0 || w != len) { remove(tmp); return -1; }
    remove(old);
    if (file_exists(dest) && rename(dest, old) != 0) return 1;   // in use: finish later
    if (rename(tmp, dest) != 0) { rename(old, dest); return 1; }
    remove(old);
    return 0;
}

static void do_update(void) {
    HttpResult r;
    // The plugin goes first: it's what finishes installing the app after a restart.
    int plugin = 0;
    if (file_exists(PLUGIN_PATH)) {
        busy("Updating the auto-backup plugin...", 15);
        if (http_get(g_app.hub_addr, "/api/update/wiiu-plugin", &r) == 0)
            plugin = replace_file(PLUGIN_PATH, r.body.data, r.body.len) >= 0;
        http_result_free(&r);
    }
    busy("Downloading the update...", 40);
    if (http_get(g_app.hub_addr, "/api/update/wiiu", &r) != 0) {
        message(0, "Update failed", r.error);
        http_result_free(&r);
        return;
    }
    busy("Installing...", 80);
    int res = replace_file(APP_PATH, r.body.data, r.body.len);
    http_result_free(&r);
    if (res < 0) {
        message(0, "Update failed", "Couldn't write to the SD card. Is it full or locked?");
        return;
    }
    char m[300];
    if (res == 0)
        snprintf(m, sizeof(m), "SaveRelay %s is installed. Press HOME to close SaveRelay, then open it again.%s",
                 g_update_version, plugin ? " Restart your Wii U to update the auto-backup plugin too." : "");
    else
        snprintf(m, sizeof(m), "SaveRelay %s is downloaded. To finish installing it, restart your Wii U "
                 "(turn it off and on again), then open SaveRelay.", g_update_version);
    message(1, res == 0 ? "Updated!" : "Almost done", m);
}

// Leaves a short trail on the SD card while closing, so if the console ever hangs on the
// way out we can read exactly which step it got stuck on (SD:/wiiu/saverelay/exit_log.txt).
static void exit_step(const char *what) {
    FILE *f = fopen(SD_DIR "/exit_log.txt", "a");
    if (!f) return;
    fprintf(f, "%ld %s\n", (long)time(NULL), what);
    fclose(f);
}

// Let go of the console's storage before asking to leave. Holding the system/USB storage
// open while the Wii U switches back to its Menu is the leading suspect for the hang on HOME.
static int g_storage_released = 0;
static void release_storage(void) {
    if (g_storage_released) return;
    g_storage_released = 1;
    saves_cache_save();
    Mocha_UnmountFS("storage_mlc01");
    if (g_usb_mounted) Mocha_UnmountFS("storage_usb01");
    Mocha_DeInitLibrary();
    exit_step("unmounted storage");
}

// Letting go of storage can take a few seconds, so it runs on its own thread while the
// "Closing SaveRelay..." spinner keeps turning on screen.
static OSThread g_exit_thread;
static uint8_t *g_exit_stack;
#define EXIT_STACK_SIZE (64 * 1024)
static int exit_thread_main(int argc, const char **argv) {
    (void)argc; (void)argv;
    release_storage();
    return 0;
}
static int start_release_storage(void) {
    g_exit_stack = (uint8_t *)MEMAllocFromDefaultHeapEx(EXIT_STACK_SIZE, 16);
    if (!g_exit_stack) return 0;
    if (!OSCreateThread(&g_exit_thread, exit_thread_main, 0, NULL, g_exit_stack + EXIT_STACK_SIZE,
                        EXIT_STACK_SIZE, 16, OS_THREAD_ATTRIB_AFFINITY_ANY)) return 0;
    OSSetThreadName(&g_exit_thread, "SaveRelay exit");
    OSResumeThread(&g_exit_thread);
    return 1;
}

// One step of the system's app lifecycle. Like WHBProcIsRunning(), but while closing it
// writes each stage to the exit log, so a hang shows exactly where it stopped.
static int proc_running(int quitting) {
    static int last = -1;
    ProcUIStatus st = ProcUIProcessMessages(TRUE);
    if (quitting && (int)st != last) {
        const char *n = st == PROCUI_STATUS_IN_FOREGROUND ? "status: foreground" :
                        st == PROCUI_STATUS_IN_BACKGROUND ? "status: background" :
                        st == PROCUI_STATUS_RELEASE_FOREGROUND ? "status: release foreground" :
                        st == PROCUI_STATUS_EXITING ? "status: exiting" : "status: other";
        exit_step(n);
        last = (int)st;
    }
    if (st == PROCUI_STATUS_RELEASE_FOREGROUND) {
        ProcUIDrawDoneRelease();
        if (quitting) exit_step("released the foreground, waiting for the system");
    }
    return st != PROCUI_STATUS_EXITING;
}

// ---------------------------------------------------------------- main

int main(void) {
    WHBProcInit();
    // We handle HOME ourselves (it closes SaveRelay). Left on, the system's HOME menu
    // would also open on the same press, and the two fighting each other left the
    // screen stuck on the game list.
    OSEnableHomeButtonMenu(FALSE);
    screen_init();
    VPADInit();
    KPADInit();
    WPADEnableURCC(1);   // allow Pro Controllers

    memset(&g_app, 0, sizeof(g_app));
    ui_theme_default(&g_theme);
    theme_load();
    background_load();
    workers_start();
    http_tick = net_tick;
    g_app.games = g_games;
    g_app.version = APP_VERSION;
    g_app.device_label = "for Wii U";
    g_app.now = (long)time(NULL);

    busy("Starting up...", -1);
    if (Mocha_InitLibrary() != MOCHA_RESULT_SUCCESS) {
        message(0, "Needs Aroma",
                "SaveRelay couldn't access the system storage. Make sure you're running Aroma "
                "with the MochaPayload (it's included in the standard Aroma download).");
    } else {
        Mocha_MountFS("storage_mlc01", NULL, "/vol/storage_mlc01");
        g_usb_mounted = Mocha_MountFS("storage_usb01", NULL, "/vol/storage_usb01") == MOCHA_RESULT_SUCCESS;
        config_load();
        if (!g_app.hub_addr[0]) {
            busy("Looking for the hub on your network...", -1);
            if (hub_discover(g_app.hub_addr, sizeof(g_app.hub_addr), 1500) == 0) config_save();
        }
        scan_all();
        busy("Connecting to the hub...", -1);
        refresh_hub();
        g_app.view = VIEW_LIST;
        if (file_exists(APP_PATH ".new"))
            toast(0, "An update is waiting: restart your Wii U to finish installing it");
        check_for_update();
        int waiting = 0, first = -1;
        for (int i = 0; i < g_app.count; i++)
            if (ui_sync_state(&g_games[i]) == ST_SENT_TO_YOU) { waiting++; if (first < 0) first = i; }
        if (waiting) {
            g_app.sel = first;
            char t[120];
            if (waiting == 1) snprintf(t, sizeof(t), "%.50s was sent to this Wii U - press X", g_games[first].name);
            else snprintf(t, sizeof(t), "%d saves were sent to this Wii U", waiting);
            toast(1, t);
        }
    }

    int repeat = 0;
    int quitting = 0;
    int exit_waiting = 0;   // storage is still being let go of on its own thread
    while (proc_running(quitting)) {
        uint32_t trig, hold;
        read_input(&trig, &hold);

        // Auto-repeat for the d-pad, timed by the clock (not by frames) so holding a
        // direction scrolls at the same quick pace however busy drawing is.
        static OSTime repeat_at = 0;
        uint32_t dirs = hold & (VPAD_BUTTON_UP | VPAD_BUTTON_DOWN | VPAD_BUTTON_LEFT | VPAD_BUTTON_RIGHT);
        OSTime t_now = OSGetTime();
        if (dirs) {
            if (!repeat) { repeat = 1; repeat_at = t_now + OSMillisecondsToTicks(280); }
            else if (t_now >= repeat_at) { trig |= dirs; repeat_at = t_now + OSMillisecondsToTicks(70); }
        } else repeat = 0;

        g_app.now = (long)time(NULL);

        if ((trig & VPAD_BUTTON_HOME) && !quitting && g_app.view != VIEW_BUSY) {
            quitting = 1;
            busy("Closing SaveRelay...", -1);   // so it's clear HOME was noticed
            remove(SD_DIR "/exit_log.txt");
            exit_step("HOME pressed");
            if (!start_release_storage()) {   // no thread: do it here (the spinner just pauses)
                release_storage();
                exit_waiting = 0;
                SYSLaunchMenu();
                exit_step("asked the system to go to the Wii U Menu");
            } else exit_waiting = 1;
        }
        if (quitting) {
            if (exit_waiting && OSIsThreadTerminated(&g_exit_thread)) {
                int ret;
                OSJoinThread(&g_exit_thread, &ret);
                exit_waiting = 0;
                SYSLaunchMenu();
                exit_step("asked the system to go to the Wii U Menu");
            }
            OSTime start = OSGetTime();
            present();   // keeps the spinner turning (does nothing once the screen is handed back)
            int spent = (int)OSTicksToMilliseconds(OSGetTime() - start);
            OSSleepTicks(OSMillisecondsToTicks(spent < 16 ? 16 - spent : 1));
            continue;
        }

        switch (g_app.view) {
            case VIEW_LIST:
                if ((trig & VPAD_BUTTON_DOWN) && g_app.sel + 1 < g_app.count) g_app.sel++;
                if ((trig & VPAD_BUTTON_UP) && g_app.sel > 0) g_app.sel--;
                if ((trig & VPAD_BUTTON_RIGHT) && g_app.count) { g_app.sel += 7; if (g_app.sel >= g_app.count) g_app.sel = g_app.count - 1; }
                if ((trig & VPAD_BUTTON_LEFT) && g_app.count) { g_app.sel -= 7; if (g_app.sel < 0) g_app.sel = 0; }
                // A = Sync: do whatever makes this game match (download, upload, or ask).
                if ((trig & VPAD_BUTTON_A) && g_app.count) {
                    if (g_app.hub_state != HUB_ONLINE) toast(0, "Hub not connected - press - to set it up");
                    else switch (ui_smart_action(&g_games[g_app.sel])) {
                        case SMART_DOWNLOAD: case SMART_CHOOSE: ask(ACT_DOWNLOAD); break;
                        case SMART_UPLOAD: busy("Checking where it can go...", -1); open_sendto(); break;
                        default:
                            if (g_games[g_app.sel].local_empty) toast(0, "No save yet - play the game and save once");
                            else toast(1, "Already in sync - nothing to do");
                            break;
                    }
                }
                if ((trig & VPAD_BUTTON_Y) && g_app.count) {
                    if (g_app.hub_state != HUB_ONLINE) toast(0, "Hub not connected - press - to set it up");
                    else if (g_games[g_app.sel].local_empty) no_save_yet(&g_games[g_app.sel]);
                    else { busy("Checking where it can go...", -1); open_sendto(); }
                }
                if ((trig & VPAD_BUTTON_X) && g_app.count) {
                    if (g_app.hub_state != HUB_ONLINE) toast(0, "Hub not connected - press - to set it up");
                    else if (!g_games[g_app.sel].hub_version) toast(0, "This game has no save on the hub yet");
                    else ask(ACT_DOWNLOAD);
                }
                if (trig & VPAD_BUTTON_ZR) {
                    scan_all();
                    busy("Connecting to the hub...", -1);
                    refresh_hub();
                    g_app.view = VIEW_LIST;
                    toast(g_app.hub_state == HUB_ONLINE, g_app.hub_state == HUB_ONLINE ? "Refreshed" : "Couldn't reach the hub");
                }
                if ((trig & VPAD_BUTTON_R) && g_app.count) {
                    if (g_app.hub_state != HUB_ONLINE) toast(0, "Hub not connected - press - to set it up");
                    else { busy("Loading history...", -1); open_history(&g_games[g_app.sel]); }
                }
                if ((trig & VPAD_BUTTON_PLUS) && g_app.count) {
                    int n = count_unsynced();
                    if (g_app.hub_state != HUB_ONLINE) toast(0, "Hub not connected - press - to set it up");
                    else if (n == 0) toast(1, "Everything is already backed up");
                    else {
                        snprintf(g_app.dlg_title, sizeof(g_app.dlg_title), "Back up all?");
                        snprintf(g_app.dlg_body, sizeof(g_app.dlg_body),
                                 "Upload the %d save%s that aren't on the hub yet or have changed since the last upload. "
                                 "Nothing on this Wii U is changed.", n, n == 1 ? "" : "s");
                        snprintf(g_app.dlg_ok, sizeof(g_app.dlg_ok), "Back up");
                        g_app.pending = ACT_BACKUP_ALL;
                        g_app.view = VIEW_CONFIRM;
                    }
                }
                if (trig & VPAD_BUTTON_MINUS) {
                    addr_to_digits(g_app.hub_addr, g_app.edit_digits);
                    g_app.edit_cursor = 0;
                    g_app.view = VIEW_SETTINGS;
                }
                break;

            case VIEW_HISTORY:
                if ((trig & VPAD_BUTTON_DOWN) && g_app.hist_sel + 1 < g_app.hist_count) g_app.hist_sel++;
                if ((trig & VPAD_BUTTON_UP) && g_app.hist_sel > 0) g_app.hist_sel--;
                if ((trig & VPAD_BUTTON_A) && g_app.hist_count) {
                    Game *g = &g_games[g_app.sel];
                    int i = g_app.hist_sel;
                    char when[40];
                    ui_format_ago(g_app.now, g_app.hist_time[i], when, sizeof(when));
                    snprintf(g_app.dlg_title, sizeof(g_app.dlg_title), "Restore v%d?", g_app.hist_id[i]);
                    snprintf(g_app.dlg_body, sizeof(g_app.dlg_body),
                             "Put version %d of %.60s (%s, from %s) on this Wii U.\n"
                             "Your current save is backed up to the SD card first.",
                             g_app.hist_id[i], g->name, when, g_app.hist_dev[i]);
                    snprintf(g_app.dlg_ok, sizeof(g_app.dlg_ok), "Restore");
                    g_app.pending = ACT_DOWNLOAD;
                    g_app.pending_version = i == 0 ? 0 : g_app.hist_id[i];
                    g_app.view = VIEW_CONFIRM;
                }
                if (trig & VPAD_BUTTON_B) g_app.view = VIEW_LIST;
                break;

            case VIEW_SENDTO:
                if ((trig & VPAD_BUTTON_DOWN) && g_app.dest_sel + 1 < g_app.dest_count) g_app.dest_sel++;
                if ((trig & VPAD_BUTTON_UP) && g_app.dest_sel > 0) g_app.dest_sel--;
                if (trig & VPAD_BUTTON_A) do_upload(&g_games[g_app.sel], g_app.dest_id[g_app.dest_sel], 0);
                else if (trig & VPAD_BUTTON_B) g_app.view = VIEW_LIST;
                break;

            case VIEW_CONFIRM:
                if (trig & VPAD_BUTTON_A) {
                    if (g_app.pending == ACT_UPDATE) do_update();
                    else if (g_app.pending == ACT_BACKUP_ALL) do_backup_all();
                    else if (g_app.pending == ACT_FORCE_UPLOAD) do_upload(&g_games[g_app.sel], g_retry_target, 1);
                    else if (g_app.pending == ACT_UPLOAD) do_upload(&g_games[g_app.sel], "", 0);
                    else do_download(&g_games[g_app.sel], g_app.pending_version);
                } else if (trig & VPAD_BUTTON_B) g_app.view = VIEW_LIST;
                break;

            case VIEW_MESSAGE:
                if (trig & (VPAD_BUTTON_A | VPAD_BUTTON_B)) g_app.view = VIEW_LIST;
                break;

            case VIEW_SETTINGS: {
                int s = g_app.set_sel;
                if ((trig & VPAD_BUTTON_DOWN) && s + 1 < SET_COUNT) s++;
                if ((trig & VPAD_BUTTON_UP) && s > 0) s--;
                g_app.set_sel = s;
                if (trig & VPAD_BUTTON_A) {
                    switch (s) {
                        case SET_HUB:
                            addr_to_digits(g_app.hub_addr, g_app.edit_digits);
                            g_app.edit_cursor = 0;
                            g_app.view = VIEW_HUB;
                            break;
                        case SET_FIND: {
                            busy("Looking for the hub on your network...", -1);
                            char found[64];
                            if (hub_discover(found, sizeof(found), 2000) == 0) {
                                snprintf(g_app.hub_addr, sizeof(g_app.hub_addr), "%s", found);
                                config_save();
                                busy("Connecting to the hub...", -1);
                                refresh_hub();
                                toast(g_app.hub_state == HUB_ONLINE, g_app.hub_state == HUB_ONLINE ? "Found the hub and connected" : "Found a hub, but it didn't answer");
                            } else {
                                toast(0, "No hub found. Is it running on your PC?");
                            }
                            g_app.view = VIEW_SETTINGS;
                            break;
                        }
                        case SET_THEME: busy("Loading themes...", -1); g_app.th_sel = 0; open_themes(); break;
                        case SET_WHATSNEW: busy("Loading what's new...", -1); open_whatsnew(); break;
                        case SET_REPORT: g_app.view = VIEW_REPORT; break;
                        case SET_PERF: g_app.perf = !g_app.perf; break;
                        default: break;
                    }
                }
                if (trig & VPAD_BUTTON_B) g_app.view = VIEW_LIST;
                break;
            }
            case VIEW_HUB: {
                char *d = g_app.edit_digits;
                int cur = g_app.edit_cursor;
                if ((trig & VPAD_BUTTON_RIGHT) && cur < 15) g_app.edit_cursor++;
                if ((trig & VPAD_BUTTON_LEFT) && cur > 0) g_app.edit_cursor--;
                if (trig & VPAD_BUTTON_UP) d[cur] = d[cur] == '9' ? '0' : d[cur] + 1;
                if (trig & VPAD_BUTTON_DOWN) d[cur] = d[cur] == '0' ? '9' : d[cur] - 1;
                if (trig & VPAD_BUTTON_A) {
                    digits_to_addr(d, g_app.hub_addr, sizeof(g_app.hub_addr));
                    config_save();
                    busy("Connecting to the hub...", -1);
                    refresh_hub();
                    g_app.view = VIEW_SETTINGS;
                    toast(g_app.hub_state == HUB_ONLINE, g_app.hub_state == HUB_ONLINE ? "Connected to the hub" : "Saved, but the hub didn't answer");
                }
                if (trig & VPAD_BUTTON_Y) {
                    busy("Looking for the hub on your network...", -1);
                    char found[64];
                    if (hub_discover(found, sizeof(found), 2000) == 0) {
                        addr_to_digits(found, g_app.edit_digits);
                        toast(1, "Found a hub - press A to save");
                    } else {
                        toast(0, "No hub found. Is it running on your PC?");
                    }
                    g_app.view = VIEW_HUB;
                }
                if (trig & VPAD_BUTTON_B) g_app.view = VIEW_SETTINGS;
                break;
            }
            case VIEW_THEMES: {
                int n = g_app.th_count, s = g_app.th_sel;
                if ((trig & VPAD_BUTTON_RIGHT) && s + 1 < n) s++;
                if ((trig & VPAD_BUTTON_LEFT) && s > 0) s--;
                if ((trig & VPAD_BUTTON_DOWN) && s + 3 < n) s += 3;
                else if ((trig & VPAD_BUTTON_DOWN) && s / 3 < (n - 1) / 3) s = n - 1;
                if ((trig & VPAD_BUTTON_UP) && s >= 3) s -= 3;
                g_app.th_sel = s;
                if (s / 3 < g_app.th_scroll) g_app.th_scroll = s / 3;
                if (s / 3 > g_app.th_scroll + 1) g_app.th_scroll = s / 3 - 1;
                if ((trig & VPAD_BUTTON_A) && n) {
                    ui_theme_use(&g_app.th[s]);     // instant; written to the SD card on the way out
                    char msg[80];
                    snprintf(msg, sizeof(msg), "Now using %s", g_app.th[s].name);
                    toast(1, msg);
                }
                if (trig & VPAD_BUTTON_B) { theme_save(&g_theme); g_app.view = VIEW_SETTINGS; }
                break;
            }
            case VIEW_WHATSNEW: {
                int v = g_app.wn_sel;
                if ((trig & (VPAD_BUTTON_R | VPAD_BUTTON_RIGHT)) && v + 1 < g_app.wn_count) { g_app.wn_sel++; g_app.wn_scroll = 0; }
                if ((trig & (VPAD_BUTTON_L | VPAD_BUTTON_LEFT)) && v > 0) { g_app.wn_sel--; g_app.wn_scroll = 0; }
                if (g_app.wn_count) {
                    int rows = g_app.wn_first[g_app.wn_sel + 1] - g_app.wn_first[g_app.wn_sel];
                    if ((trig & VPAD_BUTTON_DOWN) && g_app.wn_scroll + ui_whatsnew_fit(&g_app, g_app.wn_scroll) < rows) g_app.wn_scroll++;
                    if ((trig & VPAD_BUTTON_UP) && g_app.wn_scroll > 0) g_app.wn_scroll--;
                }
                if (trig & (VPAD_BUTTON_B | VPAD_BUTTON_A)) g_app.view = VIEW_SETTINGS;
                break;
            }
            case VIEW_REPORT:
                if (trig & (VPAD_BUTTON_A | VPAD_BUTTON_B)) g_app.view = VIEW_SETTINGS;
                break;
            default:
                break;
        }
        // Drawing the full screen in software is slow-ish, so only redraw when needed.
        // Also redraw whenever what's on screen changed by itself (a busy job finished,
        // the hub came online...). Without this, the last "Connecting..." screen could
        // stay up until a button was pressed.
        static int last_anim = 0, last_view = -1, last_hub = -1, last_sel = -1, last_count = -1;
        g_app.ms = now_ms();
        int animating = ui_animating(&g_app);
        int changed = g_app.view != last_view || g_app.hub_state != last_hub ||
                      g_app.sel != last_sel || g_app.count != last_count || animating != last_anim;
        last_anim = animating;
        last_view = g_app.view; last_hub = g_app.hub_state; last_sel = g_app.sel; last_count = g_app.count;
        if (trig || animating || changed || g_app.frame < 2) {
            // Draw, then wait out the rest of a 60 Hz frame so motion has an even rhythm.
            OSTime start = OSGetTime();
            present();
            int spent = (int)OSTicksToMilliseconds(OSGetTime() - start);
            if (spent < 16) OSSleepTicks(OSMillisecondsToTicks(16 - spent));
        } else OSSleepTicks(OSMillisecondsToTicks(16));
    }

    exit_step("main loop ended");
    if (exit_waiting) { int ret; OSJoinThread(&g_exit_thread, &ret); }
    for (int i = 0; i < g_app.count; i++) { free(g_games[i].icon); free(g_games[i].icon_hi); }
    release_storage();
    // Screen off first, then free its memory (the other way round, the screen can still be
    // reading memory we've already handed back).
    screen_shutdown();
    exit_step("screen off");
    // No KPADShutdown() here: with a Pro Controller connected it may hang on the way out.
    // The system cleans up controllers itself when the app closes.
    VPADShutdown();
    exit_step("done");
    WHBProcShutdown();
    return 0;
}
