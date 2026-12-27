// SaveRelay for PS Vita.
//
// Syncs your PSP saves (Adrenaline) and Vita saves (with the reSavedata plugin) with the
// SaveRelay Hub on your PC, so they move to PPSSPP / Vita3K on your Thor or PC and back.
//
// Controls: up/down choose, confirm opens a game, triangle syncs everything, L/R switch
// between PSP and Vita, SELECT opens settings, START quits. Touch works too.
#include <psp2/apputil.h>
#include <psp2/common_dialog.h>
#include <psp2/ctrl.h>
#include <psp2/ime_dialog.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/net/net.h>
#include <psp2/net/netctl.h>
#include <psp2/power.h>
#include <psp2/sysmodule.h>
#include <psp2/system_param.h>
#include <psp2/touch.h>
#include <vita2d.h>

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#include "http.h"
#include "vsaves.h"

#define APP_VERSION "1.0.0-beta.1"
#define W 960
#define H 544

// ---------------------------------------------------------------- colours (SaveRelay's own)
#define RGBA(r, g, b, a) RGBA8(r, g, b, a)
static const unsigned C_BG = RGBA(7, 8, 10, 255), C_SURFACE = RGBA(16, 18, 22, 255), C_SURFACE2 = RGBA(24, 27, 33, 255),
    C_BORDER = RGBA(34, 38, 46, 255), C_TEXT = RGBA(242, 244, 248, 255), C_MUTED = RGBA(138, 145, 158, 255),
    C_FAINT = RGBA(82, 88, 101, 255), C_ACCENT = RGBA(91, 140, 255, 255), C_GREEN = RGBA(52, 211, 153, 255),
    C_AMBER = RGBA(251, 191, 36, 255), C_RED = RGBA(248, 113, 113, 255), C_PINK = RGBA(244, 114, 182, 255);

// ---------------------------------------------------------------- app state
static vita2d_pgf *g_font;
static vita2d_texture *g_logo, *g_glow;
static Game g_games[MAX_GAMES];
static int g_count;
static int g_tab;                 // 0 PSP, 1 Vita
static int g_sel, g_scroll;
static char g_hub[64], g_device[40] = "vita", g_label[40] = "PS Vita";
static int g_hub_ok;
static char g_hub_err[128];
static int g_circle_confirm;      // Japanese consoles confirm with circle
static char g_update[32];
static char g_toast[160];
static int g_toast_frames;
static unsigned g_frame;
static int g_net_ok;

// what's on screen right now, for touch
typedef struct { int x, y, w, h, id; } Hit;
static Hit g_hits[64];
static int g_nhits;
static void hit(int x, int y, int w, int h, int id) {
    if (g_nhits < 64) g_hits[g_nhits++] = (Hit){ x, y, w, h, id };
}

// ---------------------------------------------------------------- drawing helpers
static void text(int x, int y, unsigned col, float scale, const char *s) { vita2d_pgf_draw_text(g_font, x, y, col, scale, s); }
static int text_w(float scale, const char *s) { return vita2d_pgf_text_width(g_font, scale, s); }
static void textf(int x, int y, unsigned col, float scale, const char *fmt, ...) {
    char b[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b, sizeof(b), fmt, ap);
    va_end(ap);
    text(x, y, col, scale, b);
}
// Cut text with "..." so it fits in w pixels.
static void text_fit(int x, int y, unsigned col, float scale, const char *s, int w) {
    if (text_w(scale, s) <= w) { text(x, y, col, scale, s); return; }
    char b[256];
    snprintf(b, sizeof(b), "%s", s);
    size_t n = strlen(b);
    while (n > 1) {
        b[--n] = 0;
        char t[260];
        snprintf(t, sizeof(t), "%s...", b);
        if (text_w(scale, t) <= w) { text(x, y, col, scale, t); return; }
    }
}
static unsigned alpha(unsigned c, int a) { return (c & 0x00FFFFFF) | ((unsigned)a << 24); }

static void rrect(int x, int y, int w, int h, int r, unsigned col) {
    if (r * 2 > h) r = h / 2;
    if (r * 2 > w) r = w / 2;
    vita2d_draw_rectangle(x + r, y, w - 2 * r, h, col);
    vita2d_draw_rectangle(x, y + r, r, h - 2 * r, col);
    vita2d_draw_rectangle(x + w - r, y + r, r, h - 2 * r, col);
    vita2d_draw_fill_circle(x + r, y + r, r, col);
    vita2d_draw_fill_circle(x + w - r - 1, y + r, r, col);
    vita2d_draw_fill_circle(x + r, y + h - r - 1, r, col);
    vita2d_draw_fill_circle(x + w - r - 1, y + h - r - 1, r, col);
}
static void rrect_border(int x, int y, int w, int h, int r, unsigned border, unsigned fill) {
    rrect(x, y, w, h, r, border);
    rrect(x + 1, y + 1, w - 2, h - 2, r > 1 ? r - 1 : 0, fill);
}

// PlayStation button symbols, drawn so they look right in any font.
enum { BTN_CROSS, BTN_CIRCLE, BTN_TRIANGLE, BTN_SQUARE, BTN_L, BTN_R, BTN_SELECT, BTN_START };
static void button_icon(int kind, int cx, int cy) {
    const unsigned bg = C_SURFACE2, fg = C_TEXT;
    if (kind >= BTN_L) {
        const char *t = kind == BTN_L ? "L" : kind == BTN_R ? "R" : kind == BTN_SELECT ? "SELECT" : "START";
        int w = text_w(0.62f, t) + 14;
        rrect(cx - w / 2, cy - 10, w, 20, 6, bg);
        text(cx - w / 2 + 7, cy + 6, fg, 0.62f, t);
        return;
    }
    vita2d_draw_fill_circle(cx, cy, 11, bg);
    if (kind == BTN_CROSS) {
        for (int t = -1; t <= 1; t++) {
            vita2d_draw_line(cx - 5 + t, cy - 5, cx + 5 + t, cy + 5, RGBA(150, 180, 255, 255));
            vita2d_draw_line(cx + 5 + t, cy - 5, cx - 5 + t, cy + 5, RGBA(150, 180, 255, 255));
        }
    } else if (kind == BTN_CIRCLE) {
        vita2d_draw_fill_circle(cx, cy, 6, RGBA(255, 120, 130, 255));
        vita2d_draw_fill_circle(cx, cy, 4, bg);
    } else if (kind == BTN_TRIANGLE) {
        unsigned c = RGBA(90, 220, 180, 255);
        for (int t = 0; t < 2; t++) {
            vita2d_draw_line(cx, cy - 6 + t, cx - 6 + t, cy + 5, c);
            vita2d_draw_line(cx, cy - 6 + t, cx + 6 - t, cy + 5, c);
            vita2d_draw_line(cx - 6, cy + 5 - t, cx + 6, cy + 5 - t, c);
        }
    } else {
        unsigned c = RGBA(240, 150, 220, 255);
        vita2d_draw_rectangle(cx - 5, cy - 5, 10, 10, c);
        vita2d_draw_rectangle(cx - 3, cy - 3, 6, 6, bg);
    }
}
// A button hint: the symbol and what it does. Returns the width used.
static int hint(int x, int cy, int kind, const char *label) {
    int bw = kind >= BTN_L ? text_w(0.62f, kind == BTN_L ? "L" : kind == BTN_R ? "R" : kind == BTN_SELECT ? "SELECT" : "START") + 14 : 22;
    button_icon(kind, x + bw / 2, cy);
    text(x + bw + 7, cy + 7, C_MUTED, 0.78f, label);
    return bw + 7 + text_w(0.78f, label) + 22;
}
static int confirm_btn(void) { return g_circle_confirm ? BTN_CIRCLE : BTN_CROSS; }
static int cancel_btn(void) { return g_circle_confirm ? BTN_CROSS : BTN_CIRCLE; }

// A soft blue/green glow behind everything, like the hub's page. Made once.
static vita2d_texture *make_glow(void) {
    vita2d_texture *t = vita2d_create_empty_texture(W / 4, H / 4);
    if (!t) return NULL;
    unsigned *px = vita2d_texture_get_datap(t);
    int stride = vita2d_texture_get_stride(t) / 4;
    for (int y = 0; y < H / 4; y++)
        for (int x = 0; x < W / 4; x++) {
            float dx1 = (x - 25.f) / 140.f, dy1 = (y + 10.f) / 70.f;
            float dx2 = (x - 240.f) / 120.f, dy2 = (y + 4.f) / 65.f;
            float a1 = fmaxf(0.f, 1.f - sqrtf(dx1 * dx1 + dy1 * dy1));
            float a2 = fmaxf(0.f, 1.f - sqrtf(dx2 * dx2 + dy2 * dy2));
            int r = 7 + (int)(a1 * a1 * 30 + a2 * a2 * 8);
            int g = 8 + (int)(a1 * a1 * 38 + a2 * a2 * 32);
            int b = 10 + (int)(a1 * a1 * 85 + a2 * a2 * 24);
            px[y * stride + x] = RGBA(r, g, b, 255);
        }
    vita2d_texture_set_filters(t, SCE_GXM_TEXTURE_FILTER_LINEAR, SCE_GXM_TEXTURE_FILTER_LINEAR);
    return t;
}

// ---------------------------------------------------------------- input
typedef struct { unsigned now, down; int touched, tx, ty; } Input;
static unsigned g_prev_buttons;
static int g_hold_frames, g_was_touching, g_tx, g_ty;

static void read_input(Input *in) {
    SceCtrlData pad;
    memset(&pad, 0, sizeof(pad));
    sceCtrlPeekBufferPositive(0, &pad, 1);
    unsigned b = pad.buttons;
    // the left stick moves through lists too
    if (pad.ly < 40) b |= SCE_CTRL_UP;
    if (pad.ly > 215) b |= SCE_CTRL_DOWN;
    in->now = b;
    in->down = b & ~g_prev_buttons;
    // hold up/down to scroll
    if (b & (SCE_CTRL_UP | SCE_CTRL_DOWN)) {
        if (++g_hold_frames > 22 && g_hold_frames % 5 == 0) in->down |= b & (SCE_CTRL_UP | SCE_CTRL_DOWN);
    } else g_hold_frames = 0;
    g_prev_buttons = b;
    // a tap = finger lifted
    SceTouchData touch;
    memset(&touch, 0, sizeof(touch));
    sceTouchPeek(SCE_TOUCH_PORT_FRONT, &touch, 1);
    in->touched = 0;
    if (touch.reportNum > 0) {
        g_tx = touch.report[0].x / 2;
        g_ty = touch.report[0].y / 2;
        g_was_touching = 1;
    } else if (g_was_touching) {
        g_was_touching = 0;
        in->touched = 1;
        in->tx = g_tx;
        in->ty = g_ty;
    }
}
static int tapped(const Input *in) {
    if (!in->touched) return -1;
    for (int i = g_nhits - 1; i >= 0; i--) {
        Hit *h = &g_hits[i];
        if (in->tx >= h->x && in->tx < h->x + h->w && in->ty >= h->y && in->ty < h->y + h->h) return h->id;
    }
    return -1;
}
static unsigned CONFIRM(void) { return g_circle_confirm ? SCE_CTRL_CIRCLE : SCE_CTRL_CROSS; }
static unsigned CANCEL(void) { return g_circle_confirm ? SCE_CTRL_CROSS : SCE_CTRL_CIRCLE; }

// ---------------------------------------------------------------- settings file
static void load_config(void) {
    FILE *f = fopen(SR_DIR "/config.txt", "r");
    if (!f) return;
    char line[200];
    while (fgets(line, sizeof(line), f)) {
        char k[32], v[100] = "";
        if (sscanf(line, " %31[^=]=%99[^\r\n]", k, v) < 1) continue;
        if (!strcmp(k, "server")) snprintf(g_hub, sizeof(g_hub), "%s", v);
        else if (!strcmp(k, "device") && v[0]) snprintf(g_device, sizeof(g_device), "%s", v);
        else if (!strcmp(k, "label") && v[0]) snprintf(g_label, sizeof(g_label), "%s", v);
    }
    fclose(f);
}
static void save_config(void) {
    FILE *f = fopen(SR_DIR "/config.txt", "w");
    if (!f) return;
    fprintf(f, "# SaveRelay settings\nserver=%s\ndevice=%s\nlabel=%s\n", g_hub, g_device, g_label);
    fclose(f);
}

// ---------------------------------------------------------------- frames
static void draw_background(void) {
    vita2d_set_clear_color(C_BG);
    if (g_glow) vita2d_draw_texture_scale(g_glow, 0, 0, 4.f, 4.f);
}
static void draw_spinner(int cx, int cy, int r) {
    for (int i = 0; i < 12; i++) {
        float a = (i / 12.f) * 6.2832f + g_frame * 0.12f;
        int alpha_v = 40 + (int)(215.f * i / 11.f);
        vita2d_draw_fill_circle(cx + cosf(a) * r, cy + sinf(a) * r, 3.2f, alpha(C_ACCENT, alpha_v));
    }
}

// While waiting on the network: keep the screen moving and show what's happening.
static char g_busy_text[160];
static int g_busy_pct = -1;
static void draw_main(void);
static void busy_frame(void) {
    static unsigned last;
    unsigned now = sceKernelGetProcessTimeLow();
    if (now - last < 15000) return;      // ~60 fps is plenty
    last = now;
    sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DISABLE_AUTO_SUSPEND);
    g_frame++;
    vita2d_start_drawing();
    vita2d_clear_screen();
    draw_main();
    vita2d_draw_rectangle(0, 0, W, H, RGBA(0, 0, 0, 150));
    int w = 520, h = 130, x = (W - w) / 2, y = (H - h) / 2;
    rrect_border(x, y, w, h, 18, C_BORDER, C_SURFACE);
    draw_spinner(x + 52, y + h / 2, 16);
    text_fit(x + 92, y + 58, C_TEXT, 1.0f, g_busy_text, w - 116);
    if (g_busy_pct >= 0) {
        rrect(x + 92, y + 78, w - 124, 8, 4, C_SURFACE2);
        rrect(x + 92, y + 78, (w - 124) * g_busy_pct / 100, 8, 4, C_ACCENT);
    }
    vita2d_end_drawing();
    vita2d_swap_buffers();
}
static void busy(const char *t, int pct) {
    snprintf(g_busy_text, sizeof(g_busy_text), "%s", t);
    g_busy_pct = pct;
    busy_frame();
}
static void toast(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g_toast, sizeof(g_toast), fmt, ap);
    va_end(ap);
    g_toast_frames = 60 * 4;
    vsaves_log("%s", g_toast);
}

// A message box. Returns the chosen button (0 = first). With one button, any confirm closes it.
static int dialog(const char *title, const char *body, const char *b1, const char *b2, const char *b3) {
    const char *btns[3] = { b1, b2, b3 };
    int nb = b3 ? 3 : b2 ? 2 : 1, sel = 0;
    // split body into lines that fit
    char lines[16][128];
    int nl = 0;
    const int bw = 560 - 60;
    const char *p = body;
    while (*p && nl < 16) {
        char line[128] = "";
        int len = 0;
        while (*p && *p != '\n') {
            const char *wend = p;
            while (*wend && *wend != ' ' && *wend != '\n') wend++;
            char tryl[128];
            snprintf(tryl, sizeof(tryl), "%s%s%.*s", line, len ? " " : "", (int)(wend - p), p);
            if (len && text_w(0.82f, tryl) > bw) break;
            snprintf(line, sizeof(line), "%s", tryl);
            len = (int)strlen(line);
            p = wend;
            while (*p == ' ') p++;
        }
        if (*p == '\n') p++;
        snprintf(lines[nl++], 128, "%s", line);
    }
    int h = 110 + nl * 26 + 60, w = 560, x = (W - w) / 2, y = (H - h) / 2;
    Input in;
    for (int f = 0;; f++) {
        read_input(&in);
        g_frame++;
        if (f > 2) {
            if (in.down & (SCE_CTRL_LEFT | SCE_CTRL_UP)) sel = (sel + nb - 1) % nb;
            if (in.down & (SCE_CTRL_RIGHT | SCE_CTRL_DOWN)) sel = (sel + 1) % nb;
            if (in.down & CONFIRM()) return sel;
            if (in.down & CANCEL()) return nb - 1;
            int t = tapped(&in);
            if (t >= 0) return t;
        }
        vita2d_start_drawing();
        vita2d_clear_screen();
        draw_main();
        vita2d_draw_rectangle(0, 0, W, H, RGBA(0, 0, 0, 160));
        g_nhits = 0;
        rrect_border(x, y, w, h, 20, C_BORDER, C_SURFACE);
        rrect(x, y, w, 6, 3, C_ACCENT);
        text_fit(x + 30, y + 50, C_TEXT, 1.15f, title, w - 60);
        for (int i = 0; i < nl; i++) text(x + 30, y + 88 + i * 26, C_MUTED, 0.82f, lines[i]);
        int bx = x + w - 30;
        for (int i = nb - 1; i >= 0; i--) {
            int tw = text_w(0.85f, btns[i]) + 40;
            bx -= tw;
            unsigned bg = i == sel ? C_ACCENT : C_SURFACE2;
            rrect(bx, y + h - 64, tw, 42, 12, bg);
            text(bx + 20, y + h - 36, i == sel ? RGBA(255, 255, 255, 255) : C_TEXT, 0.85f, btns[i]);
            hit(bx, y + h - 64, tw, 42, i);
            bx -= 12;
        }
        vita2d_end_drawing();
        vita2d_swap_buffers();
    }
}
static void message(const char *title, const char *body) { dialog(title, body, "OK", NULL, NULL); }

// A list to choose from. Returns the index, or -1 if cancelled.
static int choose(const char *title, const char **items, int n) {
    int sel = 0, top = 0;
    const int rows = n < 7 ? n : 7, rh = 50, w = 600, h = 96 + rows * rh + 20, x = (W - w) / 2, y = (H - h) / 2;
    Input in;
    for (int f = 0;; f++) {
        read_input(&in);
        g_frame++;
        if (f > 2) {
            if (in.down & SCE_CTRL_UP) sel = (sel + n - 1) % n;
            if (in.down & SCE_CTRL_DOWN) sel = (sel + 1) % n;
            if (in.down & CONFIRM()) return sel;
            if (in.down & CANCEL()) return -1;
            int t = tapped(&in);
            if (t == 1000) return -1;
            if (t >= 0) return t;
        }
        if (sel < top) top = sel;
        if (sel >= top + rows) top = sel - rows + 1;
        vita2d_start_drawing();
        vita2d_clear_screen();
        draw_main();
        vita2d_draw_rectangle(0, 0, W, H, RGBA(0, 0, 0, 160));
        g_nhits = 0;
        hit(0, 0, W, H, 1000);
        rrect_border(x, y, w, h, 20, C_BORDER, C_SURFACE);
        rrect(x, y, w, 6, 3, C_ACCENT);
        text_fit(x + 28, y + 50, C_TEXT, 1.1f, title, w - 56);
        for (int i = 0; i < rows && top + i < n; i++) {
            int iy = y + 80 + i * rh, k = top + i;
            if (k == sel) rrect(x + 16, iy, w - 32, rh - 6, 12, C_SURFACE2);
            if (k == sel) rrect(x + 16, iy, 4, rh - 6, 2, C_ACCENT);
            text_fit(x + 34, iy + 30, k == sel ? C_TEXT : C_MUTED, 0.88f, items[k], w - 80);
            hit(x + 16, iy, w - 32, rh - 6, k);
        }
        if (n > rows) textf(x + w - 70, y + 50, C_FAINT, 0.7f, "%d/%d", sel + 1, n);
        vita2d_end_drawing();
        vita2d_swap_buffers();
    }
}

// The system keyboard. Returns 1 if the player typed something.
static int keyboard(const char *title, const char *initial, char *out, size_t outsz, int numbers) {
    static uint16_t utitle[64], uinit[128], ubuf[128];
    memset(ubuf, 0, sizeof(ubuf));
    for (int i = 0; i < 63 && title[i]; i++) utitle[i] = (uint8_t)title[i], utitle[i + 1] = 0;
    memset(uinit, 0, sizeof(uinit));
    for (int i = 0; i < 127 && initial[i]; i++) uinit[i] = (uint8_t)initial[i];
    SceImeDialogParam p;
    sceImeDialogParamInit(&p);
    p.supportedLanguages = 0;
    p.languagesForced = SCE_FALSE;
    p.type = numbers ? SCE_IME_TYPE_EXTENDED_NUMBER : SCE_IME_TYPE_BASIC_LATIN;
    p.option = 0;
    p.textBoxMode = SCE_IME_DIALOG_TEXTBOX_MODE_DEFAULT;
    p.title = utitle;
    p.maxTextLength = 60;
    p.initialText = uinit;
    p.inputTextBuffer = ubuf;
    if (sceImeDialogInit(&p) < 0) return 0;
    int done = 0, ok = 0;
    while (!done) {
        vita2d_start_drawing();
        vita2d_clear_screen();
        draw_main();
        vita2d_end_drawing();
        vita2d_common_dialog_update();
        vita2d_swap_buffers();
        if (sceImeDialogGetStatus() == SCE_COMMON_DIALOG_STATUS_FINISHED) {
            SceImeDialogResult r;
            memset(&r, 0, sizeof(r));
            sceImeDialogGetResult(&r);
            ok = r.button == SCE_IME_DIALOG_BUTTON_ENTER;
            done = 1;
        }
    }
    sceImeDialogTerm();
    if (!ok) return 0;
    size_t i = 0;
    for (; i < outsz - 1 && ubuf[i]; i++) out[i] = ubuf[i] < 128 ? (char)ubuf[i] : '?';
    out[i] = 0;
    // trim
    while (i && out[i - 1] == ' ') out[--i] = 0;
    char *s = out;
    while (*s == ' ') s++;
    memmove(out, s, strlen(s) + 1);
    return out[0] != 0;
}

// ---------------------------------------------------------------- hub
static void tick(void) { busy_frame(); }

static int hub_get(const char *path, HttpResult *r) {
    memset(r, 0, sizeof(*r));
    if (!g_hub[0]) { snprintf(r->error, sizeof(r->error), "No hub address yet"); return -1; }
    int rc = http_get(g_hub, path, r);
    if (rc == 0 && r->body.len >= 4 && !memcmp(r->body.data, "ERR ", 4)) {
        snprintf(r->error, sizeof(r->error), "%.*s", (int)(r->body.len - 4 > 120 ? 120 : r->body.len - 4), r->body.data + 4);
        char *nl = strchr(r->error, '\n');
        if (nl) *nl = 0;
        return -1;
    }
    return rc;
}
// The body as a string (it's always followed by a 0 we add here).
static char *body_str(HttpResult *r) {
    if (r->body.len == r->body.cap) {
        uint8_t *n = realloc(r->body.data, r->body.cap + 1);
        if (!n) return "";
        r->body.data = n;
        r->body.cap++;
    }
    r->body.data[r->body.len] = 0;
    return (char *)r->body.data;
}

static int hello(void) {
    char dev[80], lab[80], path[300];
    url_encode(g_device, dev, sizeof(dev));
    url_encode(g_label, lab, sizeof(lab));
    snprintf(path, sizeof(path), "/api/hello?device=%s&platforms=psp,vita&label=%s", dev, lab);
    HttpResult r;
    int rc = hub_get(path, &r);
    int ok = rc == 0 && r.body.len >= 9 && !memcmp(r.body.data, "SAVERELAY", 9);
    if (!ok) snprintf(g_hub_err, sizeof(g_hub_err), "%s", r.error[0] ? r.error : "The hub didn't answer");
    http_result_free(&r);
    return ok;
}

static void icons_free(void) {
    for (int i = 0; i < g_count; i++)
        if (g_games[i].icon) { vita2d_wait_rendering_done(); vita2d_free_texture(g_games[i].icon); g_games[i].icon = NULL; }
}

static int cmp_games(const void *a, const void *b) {
    static const int order[] = { [ST_SENT] = 0, [ST_BOTH] = 1, [ST_DOWNLOAD] = 2, [ST_AWAY] = 3, [ST_UPLOAD] = 4,
                                 [ST_DIFFERENT] = 5, [ST_LOCAL] = 6, [ST_SYNCED] = 7 };
    const Game *x = a, *y = b;
    if (order[x->state] != order[y->state]) return order[x->state] - order[y->state];
    return strcasecmp(x->name, y->name);
}

// Read the saves here, then ask the hub what it has.
static void refresh(void) {
    busy("Reading your saves...", 15);
    icons_free();
    g_count = vsaves_scan(g_games, MAX_GAMES);
    g_hub_ok = 0;
    if (g_hub[0]) {
        busy("Connecting to the hub...", 55);
        g_hub_ok = hello();
        if (g_hub_ok) {
            const char *plats[2] = { "psp", "vita" };
            for (int i = 0; i < 2; i++) {
                char path[200], dev[80];
                url_encode(g_device, dev, sizeof(dev));
                snprintf(path, sizeof(path), "/api/list/%s?device=%s", plats[i], dev);
                HttpResult r;
                if (hub_get(path, &r) == 0) vsaves_apply_hub(g_games, &g_count, MAX_GAMES, plats[i], body_str(&r));
                http_result_free(&r);
            }
            busy("Checking for updates...", 85);
            HttpResult r;
            g_update[0] = 0;
            if (hub_get("/api/update?target=vita&have=" APP_VERSION, &r) == 0) {
                char *s = body_str(&r);
                if (!strncmp(s, "UPDATE ", 7)) sscanf(s + 7, "%31[^|\n]", g_update);
            }
            http_result_free(&r);
        }
    }
    vsaves_states(g_games, g_count);
    qsort(g_games, (size_t)g_count, sizeof(Game), cmp_games);
    g_sel = 0;
    g_scroll = 0;
    vsaves_log("Found %d saves; hub %s", g_count, g_hub_ok ? "online" : "offline");
}

// ---------------------------------------------------------------- the list
static int visible(Game **out, int max) {
    int n = 0;
    for (int i = 0; i < g_count && n < max; i++)
        if (!strcmp(g_games[i].platform, g_tab == 0 ? "psp" : "vita")) out[n++] = &g_games[i];
    return n;
}
static int count_tab(int tab) {
    int n = 0;
    for (int i = 0; i < g_count; i++) if (!strcmp(g_games[i].platform, tab == 0 ? "psp" : "vita")) n++;
    return n;
}

static const char *state_label(SyncState s, unsigned *col) {
    switch (s) {
    case ST_SYNCED: *col = C_GREEN; return "Synced";
    case ST_UPLOAD: *col = C_ACCENT; return "Changed here";
    case ST_DOWNLOAD: *col = C_AMBER; return "Newer on hub";
    case ST_BOTH: *col = C_RED; return "Both changed";
    case ST_DIFFERENT: *col = C_AMBER; return "Different";
    case ST_SENT: *col = C_PINK; return "Sent to you";
    case ST_AWAY: *col = C_AMBER; return "On the hub";
    default: *col = C_MUTED; return "Not on hub";
    }
}

static void ago(long t, char *out, size_t n) {
    long now = (long)time(NULL), d = now - t;
    if (t <= 0) snprintf(out, n, "a while ago");
    else if (d < 60) snprintf(out, n, "just now");
    else if (d < 3600) snprintf(out, n, "%ld min ago", d / 60);
    else if (d < 86400) snprintf(out, n, "%ld h ago", d / 3600);
    else snprintf(out, n, "%ld day%s ago", d / 86400, d / 86400 == 1 ? "" : "s");
}

static void draw_icon(Game *g, int x, int y, int size) {
    if (!g->icon && !g->icon_tried) {
        g->icon_tried = 1;
        if (g->icon_path[0]) g->icon = vita2d_load_PNG_file(g->icon_path);
    }
    vita2d_texture *t = g->icon;
    if (t) {
        int tw = vita2d_texture_get_width(t), th = vita2d_texture_get_height(t);
        float s = (float)size / (tw > th ? tw : th);
        rrect(x, y, size, size, 8, RGBA(0, 0, 0, 255));
        vita2d_draw_texture_scale(t, x + (size - tw * s) / 2, y + (size - th * s) / 2, s, s);
        return;
    }
    // no picture: the first letters on a colour from the name
    unsigned h = 5381;
    for (const char *p = g->name; *p; p++) h = h * 33 + (unsigned char)*p;
    rrect(x, y, size, size, 10, RGBA(40 + h % 60, 50 + (h >> 8) % 60, 80 + (h >> 16) % 70, 255));
    char ini[3] = { g->name[0], 0, 0 };
    const char *sp = strchr(g->name, ' ');
    if (sp && sp[1]) ini[1] = sp[1];
    float sc = size > 60 ? 1.6f : 0.95f;
    text(x + (size - text_w(sc, ini)) / 2, y + size / 2 + (size > 60 ? 13 : 8), C_TEXT, sc, ini);
}

static void draw_main(void) {
    draw_background();
    // header
    if (g_logo) vita2d_draw_texture_scale(g_logo, 22, 14, 40.f / vita2d_texture_get_width(g_logo), 40.f / vita2d_texture_get_height(g_logo));
    text(74, 44, C_TEXT, 1.25f, "SaveRelay");
    text(74 + text_w(1.25f, "SaveRelay") + 8, 44, C_FAINT, 0.8f, "for PS Vita");
    char pill[100];
    unsigned dot = g_hub_ok ? C_GREEN : C_RED;
    if (!g_hub[0]) snprintf(pill, sizeof(pill), "No hub set up");
    else if (g_hub_ok) snprintf(pill, sizeof(pill), "Hub %s", g_hub);
    else snprintf(pill, sizeof(pill), "Hub offline");
    int pw = text_w(0.78f, pill) + 44;
    rrect_border(W - 22 - pw, 18, pw, 34, 17, C_BORDER, C_SURFACE);
    vita2d_draw_fill_circle(W - 22 - pw + 18, 35, 5, dot);
    text(W - 22 - pw + 30, 41, C_TEXT, 0.78f, pill);
    hit(W - 22 - pw, 18, pw, 34, 900);
    // tabs
    const char *tabs[2] = { "PSP", "Vita" };
    int tx = 22;
    for (int i = 0; i < 2; i++) {
        char t[40];
        snprintf(t, sizeof(t), "%s   %d", tabs[i], count_tab(i));
        int w = text_w(0.82f, t) + 34;
        if (i == g_tab) rrect(tx, 66, w, 34, 17, C_ACCENT);
        else rrect_border(tx, 66, w, 34, 17, C_BORDER, C_SURFACE);
        text(tx + 17, 89, i == g_tab ? RGBA(255, 255, 255, 255) : C_MUTED, 0.82f, t);
        hit(tx, 66, w, 34, 800 + i);
        tx += w + 10;
    }
    if (g_update[0]) {
        char u[80];
        snprintf(u, sizeof(u), "Update %s ready", g_update);
        int w = text_w(0.75f, u) + 30;
        rrect(tx + 8, 66, w, 34, 17, alpha(C_GREEN, 50));
        text(tx + 23, 89, C_GREEN, 0.75f, u);
        hit(tx + 8, 66, w, 34, 910);
    }

    Game *list[MAX_GAMES];
    int n = visible(list, MAX_GAMES);
    if (g_sel >= n) g_sel = n ? n - 1 : 0;
    const int lx = 22, ly = 112, lw = 540, rh = 62, rows = 6;
    if (g_sel < g_scroll) g_scroll = g_sel;
    if (g_sel >= g_scroll + rows) g_scroll = g_sel - rows + 1;
    if (!n) {
        rrect_border(lx, ly, lw, rows * rh - 6, 18, C_BORDER, C_SURFACE);
        if (g_tab == 0) {
            text(lx + 30, ly + 60, C_TEXT, 1.0f, "No PSP saves yet");
            text(lx + 30, ly + 94, C_MUTED, 0.8f, "Play a PSP game in Adrenaline and save once.");
            text(lx + 30, ly + 120, C_MUTED, 0.8f, "Saves from your other devices show up here too.");
        } else if (!vsaves_vita_mode()[0]) {
            text(lx + 30, ly + 60, C_TEXT, 1.0f, "Vita saves need one plugin");
            text(lx + 30, ly + 94, C_MUTED, 0.8f, "Vita games lock their saves. The free reSavedata");
            text(lx + 30, ly + 120, C_MUTED, 0.8f, "plugin keeps them unlocked so they can sync.");
            text(lx + 30, ly + 154, C_ACCENT, 0.8f, "Press SELECT > Help with Vita saves.");
        } else {
            text(lx + 30, ly + 60, C_TEXT, 1.0f, "No Vita saves yet");
            text(lx + 30, ly + 94, C_MUTED, 0.8f, "Play a game and save once, then come back.");
        }
    }
    for (int i = 0; i < rows && g_scroll + i < n; i++) {
        Game *g = list[g_scroll + i];
        int y = ly + i * rh, on = g_scroll + i == g_sel;
        if (on) {
            rrect_border(lx, y, lw, rh - 6, 16, alpha(C_ACCENT, 200), C_SURFACE2);
        } else rrect(lx, y, lw, rh - 6, 16, alpha(C_SURFACE, 235));
        draw_icon(g, lx + 10, y + 7, 42);
        unsigned sc;
        const char *sl = state_label(g->state, &sc);
        int chip = text_w(0.66f, sl) + 22;
        text_fit(lx + 64, y + 26, C_TEXT, 0.88f, g->name, lw - 64 - chip - 24);
        char when[40], sub[120];
        ago(g->has_local ? g->local_time : g->hub_time, when, sizeof(when));
        snprintf(sub, sizeof(sub), "%s  -  %s", g->id, g->has_local ? when : "not on this Vita yet");
        text_fit(lx + 64, y + 46, C_FAINT, 0.68f, sub, lw - 64 - chip - 24);
        rrect(lx + lw - chip - 12, y + 16, chip, 24, 12, alpha(sc, 46));
        text(lx + lw - chip - 1, y + 33, sc, 0.66f, sl);
        hit(lx, y, lw, rh - 6, i);
    }
    if (n > rows) {   // scroll bar
        int th = (rows * rh - 6) * rows / n, ty = ly + (rows * rh - 6 - th) * g_scroll / (n - rows);
        rrect(lx + lw + 6, ly, 4, rows * rh - 6, 2, C_SURFACE2);
        rrect(lx + lw + 6, ty, 4, th, 2, C_FAINT);
    }

    // details of the selected game
    const int dx = 584, dw = W - 22 - dx;
    rrect_border(dx, ly, dw, rows * rh - 6, 18, C_BORDER, C_SURFACE);
    if (n) {
        Game *g = list[g_sel];
        draw_icon(g, dx + 20, ly + 20, 80);
        unsigned sc;
        const char *sl = state_label(g->state, &sc);
        int chip = text_w(0.7f, sl) + 24;
        rrect(dx + 116, ly + 26, chip, 26, 13, alpha(sc, 46));
        text(dx + 128, ly + 44, sc, 0.7f, sl);
        textf(dx + 116, ly + 82, C_FAINT, 0.7f, "%s  -  %s", !strcmp(g->platform, "psp") ? "PSP" : "PS Vita", g->id);
        // name, up to two lines
        char nm[128];
        snprintf(nm, sizeof(nm), "%s", g->name);
        if (text_w(1.0f, nm) > dw - 40) {
            char *cut = nm + strlen(nm);
            while (cut > nm && text_w(1.0f, nm) > dw - 40) { while (cut > nm && *cut != ' ') cut--; if (cut > nm) *cut = 0; else break; }
            text(dx + 20, ly + 132, C_TEXT, 1.0f, nm);
            text_fit(dx + 20, ly + 158, C_TEXT, 1.0f, g->name + strlen(nm) + 1, dw - 40);
        } else text(dx + 20, ly + 132, C_TEXT, 1.0f, nm);
        int yy = ly + 196;
        char when[40];
        text(dx + 20, yy, C_FAINT, 0.68f, "ON THIS VITA");
        if (g->has_local) { ago(g->local_time, when, sizeof(when)); textf(dx + 20, yy + 22, C_MUTED, 0.78f, "Saved %s", when); }
        else text(dx + 20, yy + 22, C_MUTED, 0.78f, "Not here yet");
        text(dx + 20, yy + 56, C_FAINT, 0.68f, "ON THE HUB");
        if (g->on_hub) {
            ago(g->hub_time, when, sizeof(when));
            char hb[160];
            snprintf(hb, sizeof(hb), "v%d from %s, %s", g->hub_version, g->hub_device, when);
            text_fit(dx + 20, yy + 78, C_MUTED, 0.78f, hb, dw - 40);
        } else text(dx + 20, yy + 78, C_MUTED, 0.78f, g_hub_ok ? "Not uploaded yet" : "Hub offline");
        int bx = dx + 20, by = ly + rows * rh - 40;
        bx += hint(bx, by, confirm_btn(), "Open");
    }

    // bottom bar
    int bx = 22, by = H - 22;
    bx += hint(bx, by, BTN_TRIANGLE, "Sync everything");
    bx += hint(bx, by, BTN_SQUARE, "Refresh");
    bx += hint(bx, by, BTN_L, "");
    bx -= 22;
    bx += hint(bx, by, BTN_R, "PSP / Vita");
    bx += hint(bx, by, BTN_SELECT, "Settings");
    hint(bx, by, BTN_START, "Exit");
    textf(W - 22 - text_w(0.62f, APP_VERSION), by + 5, C_FAINT, 0.62f, "%s", APP_VERSION);

    if (g_toast_frames > 0) {
        int a = g_toast_frames > 30 ? 255 : g_toast_frames * 8;
        int w = text_w(0.82f, g_toast) + 48, x = (W - w) / 2, y = H - 92;
        rrect(x, y, w, 40, 20, alpha(C_SURFACE2, a));
        vita2d_draw_fill_circle(x + 20, y + 20, 5, alpha(C_GREEN, a));
        text(x + 34, y + 27, alpha(C_TEXT, a), 0.82f, g_toast);
    }
}

// ---------------------------------------------------------------- actions
static Game *selected(void) {
    Game *list[MAX_GAMES];
    int n = visible(list, MAX_GAMES);
    return n ? list[g_sel < n ? g_sel : n - 1] : NULL;
}

static int upload(Game *g, const char *target, const char *target_label, int force, int quiet) {
    busy("Packing the save...", 20);
    Buffer b = {0};
    if (vsaves_pack(g, &b) <= 0) {
        buf_free(&b);
        if (!quiet) message("Upload failed", "Couldn't read this save.");
        return 0;
    }
    char name[260], dev[80], tgt[80], path[600];
    url_encode(g->name, name, sizeof(name));
    url_encode(g_device, dev, sizeof(dev));
    url_encode(target ? target : "", tgt, sizeof(tgt));
    snprintf(path, sizeof(path), "/api/save/%s/%s?name=%s&device=%s&target=%s%s", g->platform, g->id, name, dev, tgt,
             force ? "&force=1" : "");
    char what[200];
    snprintf(what, sizeof(what), "Uploading %s...", g->name);
    busy(what, 60);
    HttpResult r;
    memset(&r, 0, sizeof(r));
    int rc = http_post(g_hub, path, b.data, b.len, "application/x-tar", &r);
    buf_free(&b);
    char *s = body_str(&r);
    if (r.status == 409 && !strncmp(s, "ERR CONFLICT|", 13)) {
        int ver = 0;
        char who[64] = "another device";
        sscanf(s + 13, "%d|%63[^|]", &ver, who);
        http_result_free(&r);
        if (quiet) return 0;
        char body[400];
        snprintf(body, sizeof(body), "%s uploaded a different %s save (v%d) since this Vita last synced.\n\n"
                 "Keep this Vita's save? The other one stays on the hub, you can get it back from the game's versions.",
                 who, g->name, ver);
        if (dialog("Both changed", body, "Keep this one", "Cancel", NULL) == 0) return upload(g, target, target_label, 1, 0);
        return 0;
    }
    if (rc != 0 || strncmp(s, "OK", 2)) {
        char body[300];
        snprintf(body, sizeof(body), "%s\n\nIs SaveRelay running on your PC, and is this Vita on the same Wi-Fi?",
                 r.error[0] ? r.error : (r.body.len > 4 ? s + 4 : "The hub didn't accept the save."));
        http_result_free(&r);
        if (!quiet) message("Upload failed", body);
        return 0;
    }
    int v = atoi(s + 3);
    http_result_free(&r);
    if (target) toast("Sent %s to %s", g->name, target_label);
    else if (!quiet) toast("Uploaded %s (v%d)", g->name, v);
    return 1;
}

static int download(Game *g, int version, int quiet) {
    if (!quiet) {
        char body[400];
        if (g->has_local)
            snprintf(body, sizeof(body), "Replace this Vita's %s save with %s%d from the hub?\n\nYour current save is backed up first.",
                     g->name, version ? "version " : "v", version ? version : g->hub_version);
        else snprintf(body, sizeof(body), "Put %s's save (v%d from %s) on this Vita?", g->name, version ? version : g->hub_version, g->hub_device);
        if (dialog("Download save?", body, "Download", "Cancel", NULL) != 0) return 0;
    }
    char dev[80], path[300], what[200];
    url_encode(g_device, dev, sizeof(dev));
    if (version) snprintf(path, sizeof(path), "/api/save/%s/%s/%d?device=%s", g->platform, g->id, version, dev);
    else snprintf(path, sizeof(path), "/api/save/%s/%s?device=%s", g->platform, g->id, dev);
    snprintf(what, sizeof(what), "Downloading %s...", g->name);
    busy(what, 40);
    HttpResult r;
    if (hub_get(path, &r) != 0 || r.status != 200) {
        char body[200];
        snprintf(body, sizeof(body), "%s", r.error[0] ? r.error : "Couldn't get the save from the hub.");
        http_result_free(&r);
        if (!quiet) message("Download failed", body);
        return 0;
    }
    busy("Writing the save...", 80);
    char err[220] = "";
    int n = vsaves_restore(g, r.body.data, r.body.len, err, sizeof(err));
    http_result_free(&r);
    if (n < 0) {
        vsaves_log("restore %s failed: %s", g->id, err);
        if (!quiet) message("Download failed", err);
        return 0;
    }
    if (!quiet) toast("%s is ready to play", g->name);
    return 1;
}

static void send_to(Game *g) {
    char path[200], ex[80];
    url_encode(g_device, ex, sizeof(ex));
    snprintf(path, sizeof(path), "/api/devices?platform=%s&exclude=%s", g->platform, ex);
    busy("Finding your devices...", 50);
    HttpResult r;
    if (hub_get(path, &r) != 0) { http_result_free(&r); message("Send to", "Couldn't reach the hub."); return; }
    char ids[16][48], labels[16][64];
    const char *items[16];
    int n = 0;
    char *s = body_str(&r);
    while (*s && n < 16) {
        char line[200];
        int len = 0;
        while (s[len] && s[len] != '\n') len++;
        snprintf(line, sizeof(line), "%.*s", len, s);
        s += len + (s[len] == '\n');
        if (sscanf(line, "%47[^|]|%63[^|]", ids[n], labels[n]) == 2) { items[n] = labels[n]; n++; }
    }
    http_result_free(&r);
    if (!n) {
        message("Send to", !strcmp(g->platform, "psp")
            ? "No other devices play PSP games yet. On your Thor, set up PPSSPP in SaveRelay's settings, then try again."
            : "No other devices play Vita games yet.");
        return;
    }
    char title[160];
    snprintf(title, sizeof(title), "Send %s to...", g->name);
    int k = choose(title, items, n);
    if (k >= 0) upload(g, ids[k], labels[k], 0, 0);
}

static void versions(Game *g) {
    char path[200];
    snprintf(path, sizeof(path), "/api/history/%s/%s", g->platform, g->id);
    busy("Loading versions...", 50);
    HttpResult r;
    if (hub_get(path, &r) != 0) { http_result_free(&r); message("Versions", "Couldn't reach the hub."); return; }
    static char lines[40][120];
    int ids[40], n = 0;
    const char *items[40];
    char *s = body_str(&r);
    while (*s && n < 40) {
        char line[300];
        int len = 0;
        while (s[len] && s[len] != '\n') len++;
        snprintf(line, sizeof(line), "%.*s", len, s);
        s += len + (s[len] == '\n');
        int id = 0;
        long t = 0;
        char dev[64] = "", label[64] = "";
        if (sscanf(line, "%d|%ld|%63[^|]|%*[^|]|%63[^\n]", &id, &t, dev, label) >= 3) {
            char when[40];
            ago(t, when, sizeof(when));
            snprintf(lines[n], sizeof(lines[n]), "v%d   %s from %s%s%s%s", id, when, dev, label[0] ? "   \"" : "", label,
                     label[0] ? "\"" : "");
            ids[n] = id;
            items[n] = lines[n];
            n++;
        }
    }
    http_result_free(&r);
    if (!n) { message("Versions", "No versions on the hub yet."); return; }
    char title[160];
    snprintf(title, sizeof(title), "%s - versions", g->name);
    int k = choose(title, items, n);
    if (k >= 0) download(g, ids[k], 0);
}

static void game_menu(Game *g) {
    if (!g_hub_ok) {
        char body[300];
        snprintf(body, sizeof(body), "%s\n\nCheck that SaveRelay is running on your PC and that this Vita is on the same Wi-Fi. "
                 "The address is in SELECT > Settings.", g_hub[0] ? g_hub_err : "Set up the hub first.");
        message("Hub offline", body);
        return;
    }
    const char *items[6];
    int acts[6], n = 0;
    char down[160];
    // the most useful thing first
    int want_down = g->state == ST_SENT || g->state == ST_DOWNLOAD || g->state == ST_AWAY;
    if (g->on_hub) snprintf(down, sizeof(down), "Download the hub's copy (v%d from %s)", g->hub_version, g->hub_device);
    if (want_down) { items[n] = down; acts[n++] = 1; }
    if (g->has_local) { items[n] = "Upload this save to the hub"; acts[n++] = 0; }
    if (g->on_hub && !want_down) { items[n] = down; acts[n++] = 1; }
    if (g->has_local) { items[n] = "Send to another device..."; acts[n++] = 2; }
    if (g->on_hub) { items[n] = "Older versions..."; acts[n++] = 3; }
    items[n] = "Back"; acts[n++] = 9;
    int k = choose(g->name, items, n);
    if (k < 0) return;
    int did = 0;
    switch (acts[k]) {
    case 0: did = upload(g, NULL, NULL, 0, 0); break;
    case 1: did = download(g, 0, 0); break;
    case 2: send_to(g); did = 1; break;
    case 3: versions(g); did = 1; break;
    }
    if (did) refresh();
}

static void sync_everything(void) {
    if (!g_hub_ok) { message("Hub offline", "Connect to the hub first (SELECT > Settings)."); return; }
    int ups = 0, downs = 0;
    for (int i = 0; i < g_count; i++) {
        SyncState s = g_games[i].state;
        if (s == ST_UPLOAD || s == ST_LOCAL) ups++;
        if ((s == ST_DOWNLOAD || s == ST_SENT || s == ST_AWAY) && (strcmp(g_games[i].platform, "vita") || vsaves_vita_mode()[0])) downs++;
    }
    int both = 0;
    for (int i = 0; i < g_count; i++) if (g_games[i].state == ST_BOTH || g_games[i].state == ST_DIFFERENT) both++;
    if (!ups && !downs) {
        message("All synced", both ? "Nothing to do automatically. Some games changed on two devices: open them to choose which save to keep."
                                   : "Every save here matches the hub.");
        return;
    }
    char body[400];
    snprintf(body, sizeof(body), "Upload %d save%s that changed here and download %d newer one%s from the hub?%s",
             ups, ups == 1 ? "" : "s", downs, downs == 1 ? "" : "s",
             both ? "\n\nGames that changed on two devices are left alone, open them to choose." : "");
    if (dialog("Sync everything", body, "Sync", "Cancel", NULL) != 0) return;
    int ok = 0, bad = 0, i = 0, total = ups + downs;
    for (int k = 0; k < g_count; k++) {
        Game *g = &g_games[k];
        int r = -1;
        char what[200];
        if (g->state == ST_UPLOAD || g->state == ST_LOCAL) {
            snprintf(what, sizeof(what), "Uploading %s (%d of %d)", g->name, ++i, total);
            busy(what, i * 100 / total);
            r = upload(g, NULL, NULL, 0, 1);
        } else if ((g->state == ST_DOWNLOAD || g->state == ST_SENT || g->state == ST_AWAY) &&
                   (strcmp(g->platform, "vita") || vsaves_vita_mode()[0])) {
            snprintf(what, sizeof(what), "Downloading %s (%d of %d)", g->name, ++i, total);
            busy(what, i * 100 / total);
            r = download(g, 0, 1);
        }
        if (r == 1) ok++;
        else if (r == 0) bad++;
    }
    refresh();
    if (bad) {
        snprintf(body, sizeof(body), "%d save%s synced, %d didn't work. Open those games to try them one by one.", ok, ok == 1 ? "" : "s", bad);
        message("Done, with problems", body);
    } else toast("Synced %d save%s", ok, ok == 1 ? "" : "s");
}

// ---------------------------------------------------------------- settings
static int find_hub(void) {
    busy("Looking for your hub on this Wi-Fi...", -1);
    char found[64];
    if (hub_discover(found, sizeof(found), 1200) == 0) {
        snprintf(g_hub, sizeof(g_hub), "%s", found);
        save_config();
        return 1;
    }
    return 0;
}

static int type_hub(void) {
    char v[64];
    if (!keyboard("Hub address (shown in SaveRelay on your PC)", g_hub[0] ? g_hub : "192.168.1.", v, sizeof(v), 0)) return 0;
    if (!strchr(v, ':')) strncat(v, ":8642", sizeof(v) - strlen(v) - 1);
    snprintf(g_hub, sizeof(g_hub), "%s", v);
    save_config();
    return 1;
}

static void help_vita(void) {
    message("Vita game saves",
            "Vita games keep their saves locked to this Vita. The free reSavedata plugin keeps them unlocked, "
            "the same way Vita3K does, so SaveRelay can move them.\n\n"
            "1. Copy resavedata.skprx to ux0:tai/\n"
            "2. In ux0:tai/config.txt, under *KERNEL, add:  ux0:tai/resavedata.skprx\n"
            "3. Make the folder ux0:data/resavedata and restart your Vita.\n\n"
            "New saves then land there. Old saves: export them once with Save Manager into that folder. "
            "SavedataPlus (ux0:data/savegames) works too.");
}

static void settings(void) {
    for (;;) {
        char a[100], b[100];
        snprintf(a, sizeof(a), "Hub address:  %s", g_hub[0] ? g_hub : "not set");
        snprintf(b, sizeof(b), "This Vita's name:  %s", g_label);
        const char *items[] = { a, "Find my hub automatically", b, "Help with Vita saves", "About SaveRelay", "Back" };
        int k = choose("Settings", items, 6);
        if (k < 0 || k == 5) return;
        if (k == 0 && type_hub()) { refresh(); if (g_hub_ok) toast("Connected to the hub"); else message("Can't reach the hub", g_hub_err); }
        if (k == 1) {
            if (find_hub()) { refresh(); toast("Found your hub at %s", g_hub); }
            else message("No hub found", "SaveRelay couldn't find a hub on this Wi-Fi. Open SaveRelay on your PC, or type the address it shows.");
        }
        if (k == 2) {
            char v[40];
            if (keyboard("This Vita's name", g_label, v, sizeof(v), 0)) {
                snprintf(g_label, sizeof(g_label), "%s", v);
                save_config();
                if (g_hub_ok) hello();
                toast("This Vita is now called %s", g_label);
            }
        }
        if (k == 3) help_vita();
        if (k == 4) {
            char body[400];
            snprintf(body, sizeof(body), "SaveRelay %s for PS Vita.\n\nSyncs PSP saves (Adrenaline) with PPSSPP, and Vita saves with Vita3K, "
                     "through the SaveRelay Hub on your PC.\n\nFan-made and free. github.com/jnsoso/SaveRelay\n"
                     "Log: ux0:data/SaveRelay/log.txt", APP_VERSION);
            message("About", body);
        }
    }
}

static void get_update(void) {
    char body[300];
    snprintf(body, sizeof(body), "SaveRelay %s is out. Download it to this Vita now?\n\n"
             "Then open VitaShell, go to ux0:data/SaveRelay/ and install SaveRelay-Vita.vpk.", g_update);
    if (dialog("Update", body, "Download", "Later", NULL) != 0) return;
    busy("Downloading the update...", 40);
    HttpResult r;
    if (hub_get("/api/update/vita", &r) != 0 || r.body.len < 1000) {
        http_result_free(&r);
        message("Update failed", "Couldn't download the update. Get it from github.com/jnsoso/SaveRelay/releases instead.");
        return;
    }
    FILE *f = fopen(SR_DIR "/SaveRelay-Vita.vpk", "wb");
    int ok = f && fwrite(r.body.data, 1, r.body.len, f) == r.body.len;
    if (f) fclose(f);
    http_result_free(&r);
    if (ok) message("Downloaded", "Open VitaShell, go to ux0:data/SaveRelay/ and install SaveRelay-Vita.vpk. Your settings stay.");
    else message("Update failed", "Couldn't save the file on the memory card.");
}

// First run: find the hub by itself, or ask for its address.
static void welcome(void) {
    message("Welcome to SaveRelay",
            "SaveRelay backs up your PSP and Vita saves to the SaveRelay Hub, a small app on your PC, and moves them "
            "to PPSSPP and Vita3K on your Thor or PC.\n\nMake sure SaveRelay is open on your PC and this Vita is on the same Wi-Fi.");
    if (find_hub()) { toast("Found your hub at %s", g_hub); return; }
    if (dialog("Hub address", "SaveRelay couldn't find your hub by itself. Type the address shown in SaveRelay on your PC "
               "(like 192.168.1.20:8642).", "Type it", "Later", NULL) == 0)
        type_hub();
}

// ---------------------------------------------------------------- main
static void net_init(void) {
    if (sceSysmoduleLoadModule(SCE_SYSMODULE_NET) < 0) return;
    static char mem[1024 * 1024];
    SceNetInitParam p;
    p.memory = mem;
    p.size = sizeof(mem);
    p.flags = 0;
    int r = sceNetInit(&p);
    if (r < 0 && r != (int)0x80410201) return;    // already started
    sceNetCtlInit();
    g_net_ok = 1;
}

int main(void) {
    mkdir("ux0:data", 0777);
    mkdir(SR_DIR, 0777);
    sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG);
    sceTouchSetSamplingState(SCE_TOUCH_PORT_FRONT, SCE_TOUCH_SAMPLING_STATE_START);
    SceAppUtilInitParam ip;
    SceAppUtilBootParam bp;
    memset(&ip, 0, sizeof(ip));
    memset(&bp, 0, sizeof(bp));
    sceAppUtilInit(&ip, &bp);
    int enter = 0;
    if (sceAppUtilSystemParamGetInt(SCE_SYSTEM_PARAM_ID_ENTER_BUTTON, &enter) >= 0)
        g_circle_confirm = enter == SCE_SYSTEM_PARAM_ENTER_BUTTON_CIRCLE;

    vita2d_init();
    vita2d_set_vblank_wait(1);
    g_font = vita2d_load_default_pgf();
    g_logo = vita2d_load_PNG_file("app0:sce_sys/icon0.png");
    g_glow = make_glow();
    net_init();
    http_tick = tick;
    load_config();
    vsaves_log("SaveRelay %s started", APP_VERSION);

    if (!g_hub[0]) welcome();
    refresh();
    if (!count_tab(0) && count_tab(1)) g_tab = 1;

    Input in;
    for (;;) {
        read_input(&in);
        g_frame++;
        if (g_toast_frames > 0) g_toast_frames--;
        Game *list[MAX_GAMES];
        int n = visible(list, MAX_GAMES);
        if (in.down & SCE_CTRL_UP && n) g_sel = (g_sel + n - 1) % n;
        if (in.down & SCE_CTRL_DOWN && n) g_sel = (g_sel + 1) % n;
        if (in.down & (SCE_CTRL_LTRIGGER | SCE_CTRL_RTRIGGER | SCE_CTRL_LEFT | SCE_CTRL_RIGHT)) { g_tab ^= 1; g_sel = 0; g_scroll = 0; }
        if (in.down & CONFIRM() && n) game_menu(list[g_sel]);
        if (in.down & SCE_CTRL_TRIANGLE) sync_everything();
        if (in.down & SCE_CTRL_SQUARE) { refresh(); toast(g_hub_ok ? "Up to date" : "Hub offline"); }
        if (in.down & SCE_CTRL_SELECT) settings();
        if (in.down & SCE_CTRL_START) break;
        int t = tapped(&in);
        if (t >= 0 && t < 100) {
            int k = g_scroll + t;
            if (k == g_sel && k < n) game_menu(list[k]);
            else g_sel = k;
        } else if (t == 800 || t == 801) { g_tab = t - 800; g_sel = 0; g_scroll = 0; }
        else if (t == 900) settings();
        else if (t == 910) get_update();

        vita2d_start_drawing();
        vita2d_clear_screen();
        g_nhits = 0;
        draw_main();
        vita2d_end_drawing();
        vita2d_swap_buffers();
    }
    vita2d_fini();
    icons_free();
    sceKernelExitProcess(0);
    return 0;
}
