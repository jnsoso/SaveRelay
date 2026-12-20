#include "ui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <math.h>

SmartAction ui_smart_action(const Game *g) {
    if (g->local_empty && !g->hub_version) return SMART_NONE;   // nothing to send anywhere yet
    switch (ui_sync_state(g)) {
        case ST_HUB_NEWER: case ST_SENT_TO_YOU: return SMART_DOWNLOAD;
        case ST_LOCAL_NEWER: case ST_LOCAL_ONLY: return SMART_UPLOAD;
        case ST_CONFLICT: return SMART_CHOOSE;
        default: return SMART_NONE;
    }
}

// ---------------------------------------------------------------- layout
#define HEADER_H   100
#define FOOTER_Y   652
#define LIST_X     40
#define LIST_W     740
#define LIST_Y     112
#define ROW_H      82
#define ROW_GAP    8
#define PANEL_X    804
#define PANEL_W    436
#define VISIBLE_ROWS 6
#define LIST_BOTTOM (LIST_Y + VISIBLE_ROWS * (ROW_H + ROW_GAP) - ROW_GAP)

static const uint32_t TILE_COLORS[] = { 0x34456B, 0x4A3A6B, 0x2C5A4E, 0x6A4A36, 0x325A6B, 0x5C3A55, 0x4F5A2F };

SyncState ui_sync_state(const Game *g) {
    if (!g->hub_version) return ST_LOCAL_ONLY;
    if (g->hub_hash[0] && g->local_hash[0] && !strcmp(g->hub_hash, g->local_hash)) return ST_IN_SYNC;
    // Both changed since this console last synced: someone has to choose.
    if (g->base_hash[0] && g->local_hash[0] && strcmp(g->local_hash, g->base_hash) && strcmp(g->hub_hash, g->base_hash))
        return ST_CONFLICT;
    if (g->hub_for_me) return ST_SENT_TO_YOU;
    if (g->hub_time > g->local_time + 60) return ST_HUB_NEWER;
    return ST_LOCAL_NEWER;
}

void ui_format_ago(long now, long t, char *out, size_t sz) {
    if (t <= 0) { snprintf(out, sz, "unknown"); return; }
    long d = now - t;
    if (d < 0) d = 0;
    if (d < 60) snprintf(out, sz, "just now");
    else if (d < 3600) snprintf(out, sz, "%ld min ago", d / 60);
    else if (d < 86400) snprintf(out, sz, "%ld h ago", d / 3600);
    else if (d < 86400 * 7) snprintf(out, sz, "%ld day%s ago", d / 86400, d / 86400 == 1 ? "" : "s");
    else {
        time_t tt = (time_t)t;
        struct tm *tm = localtime(&tt);
        strftime(out, sz, "%b %d, %Y", tm);
    }
}

// ---------------------------------------------------------------- themes

UiTheme g_theme;

void ui_theme_default(UiTheme *t) {
    static const uint32_t c[9] = { 0x07080A, 0x101216, 0x181B21, 0x22262E, 0xF2F4F8, 0x8A919E, 0x525865, 0x5B8CFF, 0x34D399 };
    memset(t, 0, sizeof(*t));
    t->bg = c[0]; t->surface = c[1]; t->surface2 = c[2]; t->border = c[3]; t->text = c[4];
    t->muted = c[5]; t->faint = c[6]; t->accent = c[7]; t->accent2 = c[8];
    t->radius_pct = 100;
    snprintf(t->name, sizeof(t->name), "SaveRelay");
    snprintf(t->author, sizeof(t->author), "SaveRelay");
}

static uint32_t hex6(const char *s) {
    uint32_t v = 0;
    for (int i = 0; i < 6; i++) {
        char ch = s[i];
        int d = ch >= '0' && ch <= '9' ? ch - '0' : ch >= 'a' && ch <= 'f' ? ch - 'a' + 10 : ch >= 'A' && ch <= 'F' ? ch - 'A' + 10 : -1;
        if (d < 0) return 0xFFFFFFFF;
        v = v << 4 | (uint32_t)d;
    }
    return v;
}

int ui_theme_parse(UiTheme *t, const char *line) {
    char buf[400], *f[16];
    int n = 0;
    snprintf(buf, sizeof(buf), "%s", line);
    char *p = buf;
    while (n < 16) {
        f[n++] = p;
        char *tab = strchr(p, '\t');
        if (!tab) break;
        *tab = 0;
        p = tab + 1;
    }
    if (n < 15 || strcmp(f[0], "T") != 0) return -1;
    uint32_t c[9];
    for (int i = 0; i < 9; i++) {
        if (strlen(f[4 + i]) < 6 || (c[i] = hex6(f[4 + i])) == 0xFFFFFFFF) return -1;
    }
    ui_theme_default(t);
    t->bg = c[0]; t->surface = c[1]; t->surface2 = c[2]; t->border = c[3]; t->text = c[4];
    t->muted = c[5]; t->faint = c[6]; t->accent = c[7]; t->accent2 = c[8];
    static const char *pats[] = { "none", "dots", "grid", "scanlines", "stars", "diagonal" };
    for (int i = 0; i < 6; i++) if (!strncmp(f[13], pats[i], strlen(pats[i])) && strlen(f[13]) >= strlen(pats[i])) t->pattern = i;
    t->radius_pct = !strncmp(f[14], "sharp", 5) ? 35 : !strncmp(f[14], "round", 5) ? 150 : 100;
    t->effect = FX_NONE;
    if (n >= 16)
        for (int i = 1; i < FX_COUNT; i++) if (!strncmp(f[15], UI_EFFECTS[i], strlen(UI_EFFECTS[i]))) t->effect = i;
    snprintf(t->name, sizeof(t->name), "%s", f[2]);
    snprintf(t->author, sizeof(t->author), "%s", f[3]);
    return 0;
}

void ui_theme_use(const UiTheme *t) {
    g_theme = *t;
    gfx_radius_pct = t->radius_pct;
    ui_forget_icons();      // the cached glow behind the game picture was drawn in the old colours
}

static uint32_t tile_color(const char *id) {
    unsigned h = 5381;
    for (; *id; id++) h = h * 33 + (unsigned char)*id;
    return TILE_COLORS[h % (sizeof(TILE_COLORS) / sizeof(TILE_COLORS[0]))];
}

static void initials(const char *name, char out[3]) {
    int n = 0;
    int new_word = 1;
    for (const char *p = name; *p && n < 2; p++) {
        char ch = *p;
        int alnum = (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9');
        if (alnum && new_word) {
            // skip filler words
            if (!strncmp(p, "The ", 4) || !strncmp(p, "of ", 3) || !strncmp(p, "the ", 4)) { new_word = 0; continue; }
            out[n++] = (ch >= 'a' && ch <= 'z') ? ch - 32 : ch;
        }
        new_word = !alnum && ch != '\'';
    }
    out[n] = 0;
}

// Shrunk game icons, kept so each size of each icon is only worked out once (shrinking an
// icon is slow on the Wii U, and the list shows the same few every frame).
#define TILE_MAX 96
#define TILE_SLOTS 40
#define TILE_SKIP 0u               // outside the rounded corner (real pixels never have alpha 0)
static struct { const void *key; int size, radius; unsigned used; uint32_t px[TILE_MAX * TILE_MAX]; } g_tiles[TILE_SLOTS];
static unsigned g_tile_clock;

void (*ui_lock)(void), (*ui_unlock)(void);
static const uint32_t *tile_make(const Game *g, const unsigned *src, int size, int radius);

static const uint32_t *tile_pixels(const Game *g, int size, int radius) {
    const unsigned *src = g->icon_hi ? g->icon_hi : g->icon;
    for (int k = 0; k < TILE_SLOTS; k++)          // usually already there (see ui_prepare)
        if (g_tiles[k].key == src && g_tiles[k].size == size && g_tiles[k].radius == radius) {
            g_tiles[k].used = ++g_tile_clock;
            return g_tiles[k].px;
        }
    if (ui_lock) ui_lock();
    const uint32_t *t = tile_make(g, src, size, radius);
    if (ui_unlock) ui_unlock();
    return t;
}

static const uint32_t *tile_make(const Game *g, const unsigned *src, int size, int radius) {
    int slot = 0;
    for (int k = 0; k < TILE_SLOTS; k++) {
        if (g_tiles[k].key == src && g_tiles[k].size == size && g_tiles[k].radius == radius) {
            g_tiles[k].used = ++g_tile_clock;
            return g_tiles[k].px;
        }
        if (g_tiles[k].used < g_tiles[slot].used) slot = k;       // the least recently used
    }
    // Shrink the full-size icon by averaging each block of source pixels (sharp, no jaggies),
    // and mark the cut-off corners so it sits on any background.
    uint32_t *out = g_tiles[slot].px;
    int sz = g->icon_hi ? 128 : 64;
    int s0[TILE_MAX], s1[TILE_MAX];
    for (int i = 0; i < size; i++) {
        s0[i] = i * sz / size; s1[i] = (i + 1) * sz / size;
        if (s1[i] <= s0[i]) s1[i] = s0[i] + 1;
    }
    for (int j = 0; j < size; j++)
        for (int i = 0; i < size; i++) {
            int dx = i < radius ? radius - i : (i >= size - radius ? i - (size - radius - 1) : 0);
            int dy = j < radius ? radius - j : (j >= size - radius ? j - (size - radius - 1) : 0);
            if (dx && dy && dx * dx + dy * dy > radius * radius) { out[j * size + i] = TILE_SKIP; continue; }
            unsigned r = 0, gg = 0, b = 0, n = 0;
            for (int sy = s0[j]; sy < s1[j]; sy++)
                for (int sx = s0[i]; sx < s1[i]; sx++) {
                    unsigned p = src[sy * sz + sx];
                    r += (p >> 16) & 255; gg += (p >> 8) & 255; b += p & 255; n++;
                }
            out[j * size + i] = GFX_PX(((r / n) << 16) | ((gg / n) << 8) | (b / n));
        }
    g_tiles[slot].key = src; g_tiles[slot].size = size; g_tiles[slot].radius = radius;
    g_tiles[slot].used = ++g_tile_clock;
    return out;
}

// Game tile: real icon if the app loaded one, otherwise a coloured tile with initials.
static void draw_tile(Canvas *c, const Game *g, int x, int y, int size, int radius) {
    if (g->icon && size <= TILE_MAX) {
        const uint32_t *t = tile_pixels(g, size, radius);
        for (int j = 0; j < size; j++) {
            int py = y + j;
            if (py < c->top || py >= c->h) continue;
            uint32_t *row = &c->px[py * c->w];
            const uint32_t *src = &t[j * size];
            for (int i = 0; i < size; i++) {
                int px = x + i;
                if ((unsigned)px < (unsigned)c->w && src[i] != TILE_SKIP) row[px] = src[i];
            }
        }
        gfx_round_rect_outline(c, x, y, size, size, radius, 1, 0xFFFFFF, 30);
        return;
    }
    gfx_round_rect(c, x, y, size, size, radius, tile_color(g->title_id), 255);
    char ini[3];
    initials(g->name, ini);
    const Font *f = size >= 80 ? &font_title : &font_bold;
    int tw = gfx_text_width(f, ini);
    gfx_text(c, f, x + (size - tw) / 2, y + (size - f->line_h) / 2, ini, C_TEXT);
}

static void button_glyph(Canvas *c, int x, int y, const char *label) {
    // x,y = centre
    gfx_circle(c, x, y, 15, C_SURFACE2, 255);
    gfx_round_rect_outline(c, x - 15, y - 15, 30, 30, 15, 2, C_BORDER, 255);
    const Font *f = &font_small;
    int tw = gfx_text_width(f, label);
    gfx_text(c, f, x - tw / 2, y - f->line_h / 2, label, C_TEXT);
}

static int hint(Canvas *c, int x, int y, const char *btn, const char *label) {
    int bw = strlen(btn) > 1 ? gfx_text_width(&font_small, btn) + 24 : 30;
    if (bw == 30) button_glyph(c, x + 15, y, btn);
    else {
        gfx_round_rect(c, x, y - 15, bw, 30, 15, C_SURFACE2, 255);
        gfx_round_rect_outline(c, x, y - 15, bw, 30, 15, 2, C_BORDER, 255);
        int tw = gfx_text_width(&font_small, btn);
        gfx_text(c, &font_small, x + (bw - tw) / 2, y - font_small.line_h / 2, btn, C_TEXT);
    }
    int tx = x + bw + 10;
    return gfx_text(c, &font_body, tx, y - font_body.line_h / 2, label, C_MUTED) + 30;
}

// ---- animation timing (all in milliseconds, so motion is smooth whatever the frame rate)
#define MSG_ANIM_MS   900
#define TOAST_MS     2600
static float clamp01(float t) { return t < 0 ? 0 : t > 1 ? 1 : t; }
static float ease_out(float t) { t = clamp01(t); return 1 - (1 - t) * (1 - t) * (1 - t); }
static float ease_out_back(float t) {   // overshoots a little, then settles
    t = clamp01(t);
    const float k = 1.7f;
    float u = t - 1;
    return 1 + (k + 1) * u * u * u + k * u * u;
}
static float since(const App *a, unsigned start) { return (float)(unsigned)(a->ms - start); }

static void arrow(Canvas *c, int cx, int cy, int up, uint32_t col) {
    int d = up ? -1 : 1;
    gfx_line(c, cx, cy - 9 * d, cx, cy + 9 * d, 3, col, 255);
    gfx_line(c, cx, cy + 10 * d, cx - 7, cy + 3 * d, 3, col, 255);
    gfx_line(c, cx, cy + 10 * d, cx + 7, cy + 3 * d, 3, col, 255);
}

static void chip(Canvas *c, int x, int y, const char *text, uint32_t col, int right_align) {
    int tw = gfx_text_width(&font_small, text);
    int w = tw + 34, h = 32;
    if (right_align) x -= w;
    gfx_round_rect(c, x, y, w, h, 16, col, 40);
    gfx_circle(c, x + 15, y + h / 2, 4, col, 255);
    gfx_text(c, &font_small, x + 25, y + (h - font_small.line_h) / 2, text, col);
}

static void state_text(SyncState s, const char **label, uint32_t *col) {
    switch (s) {
        case ST_IN_SYNC:     *label = "In sync";        *col = C_GREEN;  break;
        case ST_HUB_NEWER:   *label = "Hub is newer";   *col = C_ACCENT; break;
        case ST_LOCAL_NEWER: *label = "This is newer";  *col = C_AMBER;  break;
        case ST_SENT_TO_YOU: *label = "Sent to you";    *col = C_ACCENT; break;
        case ST_CONFLICT:    *label = "Both changed";   *col = C_RED;    break;
        default:             *label = "Not on hub";     *col = C_FAINT;  break;
    }
}

// ---------------------------------------------------------------- header / footer

// The SaveRelay icon: an "S" made of two pixel arrows (blue out, green back).
// Same grid as tools/make_icon.py.
static void draw_logo(Canvas *c, int x, int y) {
    static const char *grid[16] = {
        "........a....",
        "........aa...",
        ".aaaaaaaaaa..",
        "aaaaaaaaaaa..",
        "aa......aa...",
        "aa......a....",
        "aa...........",
        ".aaaaabbbb...",
        "..aaaabbbbb..",
        "..........bb.",
        "..b.......bb.",
        ".bb.......bb.",
        "bbbbbbbbbbb..",
        "bbbbbbbbbb...",
        ".bb..........",
        "..b.........."
    };
    gfx_round_rect(c, x, y, 52, 52, 14, 0x12152C, 255);
    gfx_round_rect_outline(c, x, y, 52, 52, 14, 1, 0xFFFFFF, 22);
    // Whole 3px cells, lined up on a multiple of 3: the GamePad shows the picture at 2/3
    // size, so each cell lands on exactly 2x2 GamePad pixels and the arrows stay crisp.
    const int cell = 3;
    int ox = (x + (52 - 13 * cell) / 2) / 3 * 3, oy = (y + (52 - 16 * cell) / 2) / 3 * 3;
    for (int r = 0; r < 16; r++)
        for (int col = 0; col < 13; col++) {
            char ch = grid[r][col];
            if (ch == '.') continue;
            gfx_rect(c, ox + col * cell, oy + r * cell, cell, cell, ch == 'a' ? 0x7FA3FF : 0x4FDCAB, 255);
        }
}

static void draw_header(Canvas *c, App *a) {
    draw_logo(c, 40, 28);
    gfx_text(c, &font_title, 104, 30, "SaveRelay", C_TEXT);
    int tx = 104 + gfx_text_width(&font_title, "SaveRelay") + 14;
    gfx_text(c, &font_body, tx, 41, a->device_label, C_FAINT);

    const char *label;
    uint32_t col;
    char buf[120];
    switch (a->hub_state) {
        case HUB_ONLINE:   snprintf(buf, sizeof(buf), "Hub connected  %s", a->hub_addr); col = C_GREEN; break;
        case HUB_OFFLINE:  snprintf(buf, sizeof(buf), "Hub offline  %s", a->hub_addr);   col = C_RED;   break;
        case HUB_NOT_SET:  snprintf(buf, sizeof(buf), "No hub set - press -");           col = C_AMBER; break;
        default:           snprintf(buf, sizeof(buf), "Looking for hub...");             col = C_MUTED; break;
    }
    label = buf;
    int tw = gfx_text_width(&font_small, label);
    int w = tw + 44, x = UI_W - 40 - w, y = 36;
    gfx_round_rect(c, x, y, w, 36, 18, C_SURFACE, 255);
    gfx_round_rect_outline(c, x, y, w, 36, 18, 2, C_BORDER, 255);
    gfx_circle(c, x + 20, y + 18, 5, col, 255);
    if (a->hub_state == HUB_CHECKING) {   // a soft ring that grows and fades, once a second
        float p = (float)(a->ms % 1100) / 1100.0f;
        gfx_arc(c, x + 20, y + 18, 5 + 9 * ease_out(p), 2, 0, 6.2831853f, 0, col, (int)(150 * (1 - p)));
    }
    gfx_text(c, &font_small, x + 32, y + (36 - font_small.line_h) / 2, label, C_TEXT);
}

static void draw_footer(Canvas *c, App *a) {
    gfx_rect(c, 0, FOOTER_Y, UI_W, 1, C_BORDER, 255);
    int y = FOOTER_Y + 34, x = 40;
    switch (a->view) {
        case VIEW_REPORT:
            x = hint(c, x, y, "B", "Back");
            break;
        case VIEW_THEMES:
            x = hint(c, x, y, "D-Pad", "Choose");
            x = hint(c, x, y, "A", "Use this theme");
            x = hint(c, x, y, "B", "Back");
            gfx_text(c, &font_small, x + 10, y - font_small.line_h / 2, "Own picture: PC app, Themes page", C_FAINT);
            break;
        case VIEW_WHATSNEW:
            x = hint(c, x, y, "L/R", "Version");
            x = hint(c, x, y, "D-Pad", "Scroll");
            x = hint(c, x, y, "B", "Back");
            break;
        case VIEW_SETTINGS:
            x = hint(c, x, y, "D-Pad", "Choose");
            x = hint(c, x, y, "A", "Select");
            x = hint(c, x, y, "B", "Back");
            break;
        case VIEW_HUB:
            x = hint(c, x, y, "D-Pad", "Change digits");
            x = hint(c, x, y, "A", "Save");
            x = hint(c, x, y, "Y", "Find hub");
            x = hint(c, x, y, "B", "Back");
            break;
        case VIEW_CONFIRM:
            x = hint(c, x, y, "A", a->dlg_ok);
            x = hint(c, x, y, "B", "Cancel");
            break;
        case VIEW_MESSAGE:
            x = hint(c, x, y, "A", "OK");
            break;
        case VIEW_HISTORY:
            x = hint(c, x, y, "D-Pad", "Choose");
            x = hint(c, x, y, "A", "Restore this version");
            x = hint(c, x, y, "B", "Back");
            break;
        case VIEW_SENDTO:
            x = hint(c, x, y, "D-Pad", "Choose");
            x = hint(c, x, y, "A", "Upload");
            x = hint(c, x, y, "B", "Cancel");
            break;
        case VIEW_BUSY:
            gfx_text(c, &font_body, x, y - font_body.line_h / 2, "Please don't turn off your console...", C_MUTED);
            break;
        default:
            x = hint(c, x, y, "A", "Sync");
            x = hint(c, x, y, "X", "Download");
            x = hint(c, x, y, "Y", "Upload");
            x = hint(c, x, y, "R", "History");
            x = hint(c, x, y, "+", "Back up all");
            x = hint(c, x, y, "-", "Settings");
            break;
    }
    gfx_text_right(c, &font_small, UI_W - 40, y - font_small.line_h / 2, a->version, C_FAINT);
}

// ---------------------------------------------------------------- motion + backdrop
// The list highlight and scrolling glide to where they're going instead of jumping, and
// the background takes on the colours of the selected game, fading between games.
static struct {
    int      init;
    unsigned ms;
    float    sel, scroll;      // drawn positions, chasing a->sel / a->scroll
    float    bg[3], bg_to[3];  // backdrop tint, chasing the selected game's colour
    const Game *bg_key;
    int      view, sel_seen;   // to notice when a screen opens or the selection moves
    unsigned view_ms, sel_ms;
} M;

static float approach(float cur, float to, float dt, float tau) {
    float k = 1.0f - expf(-dt / tau);
    float v = cur + (to - cur) * k;
    return fabsf(to - v) < 0.002f ? to : v;
}

static void game_colour(const Game *g, float out[3]) {
    uint32_t c;
    if (g && g->icon) {
        unsigned r = 0, gg = 0, b = 0;
        for (int i = 0; i < 64 * 64; i += 3) {
            unsigned p = g->icon[i];
            r += (p >> 16) & 255; gg += (p >> 8) & 255; b += p & 255;
        }
        unsigned n = (64 * 64 + 2) / 3;
        c = ((r / n) << 16) | ((gg / n) << 8) | (b / n);
    } else c = g ? tile_color(g->title_id) : C_ACCENT;
    out[0] = (c >> 16) & 255; out[1] = (c >> 8) & 255; out[2] = c & 255;
}

static void motion_update(App *a) {
    const Game *g = a->count ? &a->games[a->sel] : NULL;
    float dt = M.init ? (float)(unsigned)(a->ms - M.ms) : 0;
    if (dt > 100) dt = 100;
    M.ms = a->ms;
    if (g != M.bg_key) { game_colour(g, M.bg_to); M.bg_key = g; }
    if (a->sel != M.sel_seen) { M.sel_seen = a->sel; M.sel_ms = a->ms; }
    if (!M.init) {
        M.init = 1; M.sel = a->sel; M.scroll = a->scroll;
        for (int i = 0; i < 3; i++) M.bg[i] = M.bg_to[i];
        return;
    }
    M.sel = approach(M.sel, (float)a->sel, dt, 55);
    M.scroll = approach(M.scroll, (float)a->scroll, dt, 70);
    for (int i = 0; i < 3; i++) M.bg[i] = approach(M.bg[i], M.bg_to[i], dt, 160);
}

static int motion_busy(const App *a) {
    if (!M.init) return 0;
    if (M.sel != (float)a->sel || M.scroll != (float)a->scroll) return 1;
    for (int i = 0; i < 3; i++) if (M.bg[i] != M.bg_to[i]) return 1;
    return 0;
}

// The theme's background pattern, a faint pattern in its accent colour, one row at a time.
// No divisions per pixel (the Wii U's CPU is slow at those): counters step across instead.
static uint32_t mix_col(uint32_t a, uint32_t b, int k /* 0..256 */) {
    uint32_t rb = (((a & 0xFF00FF) * (256 - k) + (b & 0xFF00FF) * k) >> 8) & 0xFF00FF;
    uint32_t g = (((a & 0x00FF00) * (256 - k) + (b & 0x00FF00) * k) >> 8) & 0x00FF00;
    return rb | g;
}

static void pattern_row(uint32_t *row, int w, int y, uint32_t base) {
    uint32_t pc = GFX_PX(mix_col(base, g_theme.accent, 30));
    switch (g_theme.pattern) {
        case PAT_DOTS: {
            int ry = y % 24;
            if (ry == 11 || ry == 12)
                for (int x = 11; x < w; x += 24) { row[x] = pc; row[x + 1] = pc; }
            break;
        }
        case PAT_GRID:
            if (y % 36 == 0) for (int x = 0; x < w; x++) row[x] = pc;
            else for (int x = 0; x < w; x += 36) row[x] = pc;
            break;
        case PAT_SCANLINES:
            if ((y & 3) == 0) { uint32_t sl = GFX_PX(mix_col(base, g_theme.accent, 22)); for (int x = 0; x < w; x++) row[x] = sl; }
            break;
        case PAT_DIAGONAL: {
            int start = 15 - (y % 16);
            for (int x = start; x < w; x += 16) { row[x] = pc; if (x + 1 < w) row[x + 1] = pc; }
            break;
        }
        case PAT_STARS: {
            // the same sky every time: each row hashes to a few fixed star positions
            uint32_t h = (uint32_t)y * 2654435761u;
            if ((h >> 28) < 3) {
                int x = (int)((h >> 8) & 2047);
                if (x < w) {
                    uint32_t sc = GFX_PX(mix_col(base, (h & 64) ? g_theme.accent2 : g_theme.accent, 120));
                    row[x] = sc;
                    if (x + 1 < w) row[x + 1] = sc;
                }
            }
            break;
        }
    }
}

// Background: a dark wash of the game's colour at the top, fading to near-black.
static uint32_t backdrop_col(int y) {
    const int base[3] = { (C_BG >> 16) & 255, (C_BG >> 8) & 255, C_BG & 255 };
    float t = (float)y / UI_H;
    float k = 0.30f * (1 - t) * (1 - t);         // strength: strongest at the top
    if (C_BG == 0) k = 0;                        // true black (OLED) themes: no coloured glow
    uint32_t col = 0;
    for (int ch = 0; ch < 3; ch++) {
        int v = (int)(base[ch] + (M.bg[ch] * 0.55f - base[ch]) * k);
        col |= (uint32_t)(v < 0 ? 0 : v > 255 ? 255 : v) << (16 - ch * 8);
    }
    return col;
}

// ---------------------------------------------------------------- background picture
// Kept twice: the picture as it came (RGB), and ready to copy to the screen, already tinted in
// the theme's background colour. The ready copy is made again when the theme changes.
static uint8_t  *g_pic_rgb;
static uint32_t *g_pic;          // UI_W x UI_H screen pixels, or NULL
static int       g_pic_dim;
static uint32_t  g_pic_bg = 0xFFFFFFFF;

void ui_set_picture(const uint8_t *rgb, int dim) {
    free(g_pic_rgb); g_pic_rgb = NULL;
    free(g_pic); g_pic = NULL;
    g_pic_bg = 0xFFFFFFFF;
    if (!rgb) return;
    g_pic_rgb = malloc((size_t)UI_W * UI_H * 3);
    g_pic = malloc((size_t)UI_W * UI_H * 4);
    if (!g_pic_rgb || !g_pic) { free(g_pic_rgb); free(g_pic); g_pic_rgb = NULL; g_pic = NULL; return; }
    memcpy(g_pic_rgb, rgb, (size_t)UI_W * UI_H * 3);
    g_pic_dim = dim < 0 ? 0 : dim > 85 ? 85 : dim;
}

int ui_has_picture(void) { return g_pic != NULL; }

// (Re)make the ready copy if the theme's background colour changed. Called from ui_prepare only.
static void picture_prepare(void) {
    if (!g_pic || g_pic_bg == C_BG) return;
    g_pic_bg = C_BG;
    const int k = g_pic_dim * 256 / 100, br = (C_BG >> 16) & 255, bgc = (C_BG >> 8) & 255, bb = C_BG & 255;
    const uint8_t *s = g_pic_rgb;
    for (int i = 0; i < UI_W * UI_H; i++, s += 3) {
        uint32_t r = (s[0] * (256 - k) + br * k) >> 8, g = (s[1] * (256 - k) + bgc * k) >> 8, b = (s[2] * (256 - k) + bb * k) >> 8;
        g_pic[i] = r << 24 | g << 16 | b << 8 | 0xFFu;
    }
}

// Rows y0..y1 of the background. Where the side panel is about to cover it (skip, if
// given), nothing is drawn: every pixel left out is time saved.
static void backdrop_rows(Canvas *c, int y0, int y1, int skip) {
    if (y0 < c->top) y0 = c->top;
    if (y1 > c->h) y1 = c->h;
    const int sy0 = LIST_Y + 32, sy1 = LIST_BOTTOM - 32, sx0 = PANEL_X, sx1 = PANEL_X + PANEL_W;
    if (g_pic && c->w == UI_W) {     // your picture, instead of the colour wash and pattern
        for (int y = y0; y < y1; y++) {
            uint32_t *row = &c->px[y * c->w];
            const uint32_t *src = &g_pic[y * UI_W];
            if (skip && y >= sy0 && y < sy1) {
                memcpy(row, src, (size_t)sx0 * 4);
                memcpy(row + sx1, src + sx1, (size_t)(c->w - sx1) * 4);
            } else {
                gfx_fresh_row(row, c->w);
                memcpy(row, src, (size_t)c->w * 4);
            }
        }
        return;
    }
    for (int y = y0; y < y1; y++) {
        uint32_t col = backdrop_col(y);
        uint32_t *row = &c->px[y * c->w];
        uint32_t p = GFX_PX(col);
        if (skip && y >= sy0 && y < sy1) {
            for (int x = 0; x < sx0; x++) row[x] = p;
            for (int x = sx1; x < c->w; x++) row[x] = p;
        } else {
            gfx_fresh_row(row, c->w);
            for (int x = 0; x < c->w; x++) row[x] = p;
        }
        if (g_theme.pattern) pattern_row(row, c->w, y, col);
    }
}


// ---------------------------------------------------------------- animated backgrounds
// Stars, snow, bubbles, fireflies, rain and aurora: the same effects, speeds and amounts as the
// hub page (srFx) and the Thor. Everything that moves is worked out once a frame in ui_prepare
// (fx_prepare), so the cores drawing bands of the frame only draw.
const char *const UI_EFFECTS[FX_COUNT] = { "none", "stars", "snow", "bubbles", "fireflies", "rain", "aurora", "code",
                                           "fireworks", "hearts", "leaves", "embers", "clovers", "spooky", "festive", "harvest" };

enum { FXK_SQUARE, FXK_CIRCLE, FXK_DOT, FXK_BUBBLE, FXK_LINE, FXK_FIREFLY, FXK_GLYPH, FXK_HEART, FXK_LEAF, FXK_MASK };

// Shapes for the holidays (clovers, bats, jack-o'-lanterns), drawn once into small alpha masks
// the first time they're needed, then stretched into place each frame (x2 says which mask).
// The same shapes as the hub page and the Thor, in a 2 x 2 box centred on 0, 0.
#define MK 56
enum { MK_CLOVER = 0, MK_BAT = 32, MK_BATRIM = 40, MK_PBODY = 48, MK_PFACE, MK_PSTEM,
       MK_MAPLE = 51, MK_ACORN = 83, MK_ACAP = 99, MK_TFA = 115, MK_TFB, MK_TBODY, MK_THEAD, MK_TEYE, MK_TBEAK, MK_TWAT, MK_COUNT };
static uint8_t g_mask[MK_COUNT][MK * MK];
static int g_mask_ready;

static int in_poly(const float *p, int n, float x, float y) {
    int in = 0;
    for (int i = 0, j = n - 1; i < n; j = i++) {
        float xi = p[2 * i], yi = p[2 * i + 1], xj = p[2 * j], yj = p[2 * j + 1];
        if ((yi > y) != (yj > y) && x < (xj - xi) * (y - yi) / (yj - yi) + xi) in = !in;
    }
    return in;
}

static int in_ell(float x, float y, float cx, float cy, float rx, float ry) {
    float dx = (x - cx) / rx, dy = (y - cy) / ry;
    return dx * dx + dy * dy <= 1;
}

// an ellipse turned by rot (rx along the turned x axis)
static int in_rell(float x, float y, float cx, float cy, float rx, float ry, float rot) {
    float dx = x - cx, dy = y - cy, c = cosf(rot), s = sinf(rot), u = (dx * c + dy * s) / rx, v = (-dx * s + dy * c) / ry;
    return u * u + v * v <= 1;
}

static void unturn(float *x, float *y, float rt) {
    float c = cosf(rt), s = sinf(rt), u = *x * c + *y * s, v = -*x * s + *y * c;
    *x = u; *y = v;
}

static int mask_group(int m) {   // 1 clovers, 2 bats, 4 pumpkin, 8 maple leaves, 16 acorns, 32 turkey
    return m < MK_BAT ? 1 : m < MK_PBODY ? 2 : m < MK_MAPLE ? 4 : m < MK_ACORN ? 8 : m < MK_TFA ? 16 : 32;
}

static int in_bat(int fr, float x, float y) {
    float f = sinf((fr + .5f) / 8 * 6.2831853f);
    float w[22] = { .08f, -.12f, .3f, -.3f, .6f, -.4f, 1, -.22f, .82f, -.02f, .74f, .14f, .58f, 0, .48f, .2f, .32f, .04f, .2f, .18f, .08f, .1f };
    for (int k = 0; k < 11; k++) w[2 * k + 1] += f * .55f * w[2 * k];
    static const float ear[] = { .03f, -.26f, .08f, -.42f, .11f, -.24f };
    float ax = fabsf(x);
    return in_poly(w, 11, ax, y) || in_ell(x, y, 0, .04f, .13f, .24f) || in_ell(x, y, 0, -.2f, .1f, .1f) || in_poly(ear, 3, ax, y);
}

static int in_shape(int m, float x, float y) {
    if (m < MK_BAT) {                       // a four-leaf clover with a stem, turned m/32 of the way round
        unturn(&x, &y, m * (6.2831853f / 32));
        static const float stem[] = { -.04f, 0, .04f, 0, .3f, .95f, .22f, .97f };
        if (in_poly(stem, 4, x, y)) return 1;
        for (int k = 0; k < 4; k++) {
            float u = x, v = y;
            unturn(&u, &v, k * 1.5707963f);
            if (in_ell(u, v, .52f, .21f, .25f, .25f) || in_ell(u, v, .52f, -.21f, .25f, .25f)) return 1;
            if (u >= 0 && u <= .5f && fabsf(v) <= u * .92f) return 1;
        }
        return 0;
    }
    if (m < MK_BATRIM) return in_bat(m - MK_BAT, x, y);                  // a bat, at one point of its flap
    if (m < MK_PBODY) return in_bat(m - MK_BATRIM, x / 1.08f, y / 1.08f);   // a faint rim, drawn behind it
    if (m == MK_PBODY)
        return in_ell(x, y, -.42f, 0, .52f, .8f) || in_ell(x, y, .42f, 0, .52f, .8f) || in_ell(x, y, 0, 0, .56f, .85f);
    if (m == MK_PSTEM) return x > -.08f && x < .08f && y > -1.02f && y < -.72f;
    if (m == MK_PFACE) {
        static const float eye[] = { .15f, -.12f, .3f, -.4f, .45f, -.12f }, nose[] = { -.08f, .06f, 0, -.08f, .08f, .06f },
                           mouth[] = { -.55f, .2f, .55f, .2f, .4f, .5f, .2f, .38f, 0, .55f, -.2f, .38f, -.4f, .5f };
        return in_poly(eye, 3, fabsf(x), y) || in_poly(nose, 3, x, y) || in_poly(mouth, 7, x, y);
    }
    if (m < MK_ACORN) {                     // a maple leaf (half of it, mirrored), turned m/32 of the way
        unturn(&x, &y, (m - MK_MAPLE) * (6.2831853f / 32));
        static const float leaf[] = { 0, -1, .15f, -.6f, .4f, -.75f, .33f, -.35f, .8f, -.45f, .58f, -.1f, .95f, .15f,
                                      .48f, .2f, .55f, .5f, .12f, .32f, .05f, .35f, .05f, .95f, 0, .95f };
        return in_poly(leaf, 13, fabsf(x), y);
    }
    if (m < MK_ACAP) {                      // an acorn: the nut...
        unturn(&x, &y, (m - MK_ACORN) * (6.2831853f / 16));
        return in_ell(x, y, 0, .15f, .42f, .55f);
    }
    if (m < MK_TFA) {                       // ...and its cap and stalk
        unturn(&x, &y, (m - MK_ACAP) * (6.2831853f / 16));
        return in_ell(x, y, 0, -.25f, .52f, .32f) || (fabsf(x) < .06f && y > -.62f && y < -.42f);
    }
    x *= 1.6f;                              // the turkey, in a box 1.6 times bigger (its tail fans out wide)
    y *= 1.6f;
    if (m == MK_TFA || m == MK_TFB) {
        for (int k = m - MK_TFA; k < 7; k += 2) {
            float an = -1.5707963f + (k - 3) * .38f;
            if (in_rell(x, y, cosf(an) * .9f, -.1f + sinf(an) * .9f, .26f, .6f, an + 1.5707963f)) return 1;
        }
        return 0;
    }
    if (m == MK_TBODY) return in_ell(x, y, 0, .15f, .55f, .6f);
    if (m == MK_THEAD) return in_ell(x, y, 0, -.45f, .25f, .25f);
    if (m == MK_TEYE) return in_ell(fabsf(x), y, .09f, -.5f, .05f, .05f);
    if (m == MK_TBEAK) { static const float b[] = { -.07f, -.38f, .07f, -.38f, 0, -.24f }; return in_poly(b, 3, x, y); }
    return in_ell(x, y, .07f, -.22f, .06f, .12f);   // the wattle
}

static void masks_make(int groups) {
    for (int m = 0; m < MK_COUNT; m++) {
        int grp = mask_group(m);
        if (!(groups & grp) || (g_mask_ready & grp)) continue;
        for (int py = 0; py < MK; py++)
            for (int px = 0; px < MK; px++) {
                int hit = 0;
                for (int sy = 0; sy < 4; sy++)
                    for (int sx = 0; sx < 4; sx++)
                        hit += in_shape(m, (px + (sx + .5f) / 4) / MK * 2 - 1, (py + (sy + .5f) / 4) / MK * 2 - 1);
                g_mask[m][py * MK + px] = (uint8_t)(hit * 255 / 16);
            }
    }
    g_mask_ready |= groups;
}

static void fx_mask(int m, float x, float y, float r, uint32_t col, float alpha);
typedef struct { float x, y, r, x2, y2; uint32_t col; int a; int kind; } FxPart;
#define FX_MAX 1200
#define AUR_N 161                       // aurora samples across the screen (every 8 pixels)
static FxPart g_fx[FX_MAX];
static int g_fx_n;
static float g_rnd[FX_MAX * 5 + 64];   // fixed random numbers, the same as the hub's rnd(i)
static unsigned g_fx_start;
static float g_aur_y[3][AUR_N], g_aur_a[3][AUR_N], g_aur_len[3];

static float fx_rnd(int i) { return i >= 0 && i < (int)(sizeof(g_rnd) / sizeof(g_rnd[0])) ? g_rnd[i] : 0.5f; }
static float fx_wrap(float v, float m) { v = fmodf(v, m); return v < 0 ? v + m : v; }

static void fx_add(int kind, float x, float y, float r, uint32_t col, float alpha) {
    if (g_fx_n >= FX_MAX || alpha <= 0.004f) return;
    FxPart *p = &g_fx[g_fx_n++];
    p->kind = kind; p->x = x; p->y = y; p->r = r; p->col = col;
    p->a = (int)(alpha > 1 ? 255 : alpha * 255);
}

static void fx_mask(int m, float x, float y, float r, uint32_t col, float alpha) {
    if (g_fx_n >= FX_MAX || alpha <= 0.004f) return;
    fx_add(FXK_MASK, x, y, r, col, alpha);
    g_fx[g_fx_n - 1].x2 = (float)m;
}

static void fx_prepare(App *a) {
    g_fx_n = 0;
    if (g_theme.effect == FX_NONE) return;
    if (!g_rnd[1]) for (int i = 0; i < (int)(sizeof(g_rnd) / sizeof(g_rnd[0])); i++) {
        double x = sin(i * 127.1 + 311.7) * 43758.5453;
        g_rnd[i] = (float)(x - floor(x));
    }
    if (!g_fx_start) g_fx_start = a->ms;
    float t = (float)(unsigned)(a->ms - g_fx_start) / 1000.0f;
    const float W = UI_W, H = UI_H, area = W * H;
    const uint32_t c0 = g_theme.accent, c1 = g_theme.accent2, c2 = g_theme.text;
#define FXN(k) ((int)(area / (k) + 0.5f) < 5 ? 5 : (int)(area / (k) + 0.5f))
    switch (g_theme.effect) {
        case FX_STARS: {
            for (int i = 0, n = FXN(3200); i < n; i++) {
                float z = .25f + fx_rnd(i) * .75f, x = fx_wrap(fx_rnd(i + 1) * W - t * 10 * z, W), y = fx_rnd(i + 2) * H;
                float tw = .55f + .45f * sinf(t * (1.5f + 2 * fx_rnd(i + 3)) + i);
                uint32_t c = i % 6 ? c2 : c1;
                fx_add(FXK_SQUARE, x, y, .7f + 1.1f * z, c, (.2f + .6f * z) * tw);
                if (fx_rnd(i + 4) > .93f) fx_add(FXK_DOT, x, y, 6 * z, c, .35f * tw);
            }
            int k = (int)(t / 6);
            float ph = t / 6 - k;
            if (fx_rnd(k * 7 + 1) > .35f && ph < .14f && g_fx_n < FX_MAX) {   // a shooting star, now and then
                float q = ph / .14f, x = fx_rnd(k * 7 + 2) * W * .7f + W * .15f + q * 240, y = fx_rnd(k * 7 + 3) * H * .35f + q * 110;
                for (int sgm = 0; sgm < 6; sgm++) {          // its tail fades out behind it
                    float f0 = sgm / 6.0f, f1 = (sgm + 1) / 6.0f;
                    fx_add(FXK_LINE, x - 170 * f0, y - 78 * f0, 1.6f, c2, .9f * (1 - q) * (1 - f0));
                    g_fx[g_fx_n - 1].x2 = x - 170 * f1; g_fx[g_fx_n - 1].y2 = y - 78 * f1;
                }
            }
            break;
        }
        case FX_FESTIVE: {
            // a string of twinkling lights along the top (then the snow, below)
            static const uint32_t more[2] = { 0x4DABFF, 0x3DDC84 };
            const float P = 220, sag = 26, top = 14, PI = 3.14159265f;
            for (int j = 0; j * P < W; j++)
                for (int s = 0; s < 16 && g_fx_n < FX_MAX; s++) {
                    float u0 = s / 16.0f, u1 = (s + 1) / 16.0f;
                    fx_add(FXK_LINE, j * P + u0 * P, top + sag * sinf(PI * u0), 1.5f, c2, .22f);
                    g_fx[g_fx_n - 1].x2 = j * P + u1 * P; g_fx[g_fx_n - 1].y2 = top + sag * sinf(PI * u1);
                }
            for (int k = 0, nb = (int)ceilf(W / 40); k < nb; k++) {
                float x = k * 40 + 20, y = top + sag * sinf(PI * fx_wrap(x, P) / P) + 7;
                float tw = .55f + .45f * sinf(t * 2.2f + k * 1.9f) * sinf(t * .7f + k * .3f);
                uint32_t c = k % 4 == 0 ? c0 : k % 4 == 1 ? c1 : more[k % 4 - 2];
                fx_add(FXK_DOT, x, y, 16, c, .5f * tw);
                fx_add(FXK_CIRCLE, x, y, 4.6f, c, .65f + .35f * tw);
                fx_add(FXK_SQUARE, x, y - 6.5f, 2, c2, .35f);
            }
        }
        // fall through: and snow
        case FX_SNOW:
            for (int i = 0, n = FXN(4200); i < n; i++) {
                float z = .25f + fx_rnd(i) * .75f;
                float y = fx_wrap(fx_rnd(i + 2) * (H + 30) + t * (14 + 34 * z), H + 30) - 15;
                float x = fx_wrap(fx_rnd(i + 1) * W + sinf(t * (.4f + .6f * fx_rnd(i + 3)) + i) * 22 * z + t * 6, W);
                float r = .8f + 2.6f * z;
                if (z > .8f) fx_add(FXK_DOT, x, y, r * 2.4f, c2, .55f * z);
                else fx_add(FXK_CIRCLE, x, y, r, c2, .2f + .55f * z);
            }
            break;
        case FX_BUBBLES:
            for (int i = 0, n = FXN(15000); i < n; i++) {
                float z = .3f + fx_rnd(i) * .7f, r = 5 + 22 * z;
                float y = H + r - fx_wrap(fx_rnd(i + 2) * (H + 2 * r) + t * (12 + 26 * z), H + 2 * r);
                float x = fx_rnd(i + 1) * W + sinf(t * (.6f + .5f * fx_rnd(i + 3)) + i * 1.7f) * 16;
                fx_add(FXK_BUBBLE, x, y, r, i % 3 ? c0 : c1, z);
            }
            break;
        case FX_FIREFLIES:
            for (int i = 0, n = FXN(13000); i < n; i++) {
                float x = (fx_rnd(i + 1) + .07f * sinf(t * .21f + i) + .04f * sinf(t * .53f + i * 2)) * W;
                float y = (fx_rnd(i + 2) + .07f * cosf(t * .17f + i * 3) + .04f * sinf(t * .41f + i)) * H;
                float s0 = .5f + .5f * sinf(t * (.9f + fx_rnd(i + 3)) + i * 2);
                fx_add(FXK_FIREFLY, x, y, 16, c1, s0 * s0);
            }
            break;
        case FX_RAIN:
            for (int i = 0, n = FXN(3800); i < n; i++) {
                float z = .35f + fx_rnd(i) * .65f, len = 16 + 26 * z;
                float y = fx_wrap(fx_rnd(i + 2) * (H + len) + t * (380 + 420 * z), H + len) - len;
                float x = fx_wrap(fx_rnd(i + 1) * W - y * .16f, W);
                // brighter at the bottom: two pieces, the top one fainter
                fx_add(FXK_LINE, x, y, 1.2f, c0, (.1f + .4f * z) * .35f);
                g_fx[g_fx_n - 1].x2 = x - len * .08f; g_fx[g_fx_n - 1].y2 = y + len * .5f;
                fx_add(FXK_LINE, x - len * .08f, y + len * .5f, 1.2f, c0, .1f + .4f * z);
                g_fx[g_fx_n - 1].x2 = x - len * .16f; g_fx[g_fx_n - 1].y2 = y + len;
            }
            break;
        case FX_CODE: {
            // falling columns of glowing characters, the bright one at the front of each trail
            static const char G[] = "0123456789ABCDEF<>=+*:;#$%&";
            const float cw = 16, chh = 17;
            for (int i = 0, nc = (int)(W / cw) + 1; i < nc; i++) {
                if (fx_rnd(i + 3) < .3f) continue;
                float sp = 55 + 120 * fx_rnd(i);
                int len = 8 + (int)(16 * fx_rnd(i + 1));
                float period = H + len * chh, hy = fx_wrap(fx_rnd(i + 2) * period + t * sp, period);
                int st = (int)(t * (3 + 5 * fx_rnd(i + 4)));
                for (int k = 0; k < len; k++) {
                    float y = hy - k * chh;
                    if (y < -chh || y > FOOTER_Y - 12) continue;     // the button hints along the bottom stay clean
                    uint32_t q = ((uint32_t)(i * 73 + k * 31 + 1) * 2654435761u) ^ ((uint32_t)(st + k * 7) * 40503u);
                    float fade = 1 - (float)k / len;
                    // fading means mixing toward the background (drawn opaque: cheaper than blending)
                    uint32_t col = k ? mix_col(g_theme.bg, c0, (int)(192 * powf(fade, 1.4f))) : c2;
                    fx_add(FXK_GLYPH, i * cw + cw / 2, y, (float)G[(q >> 3) % (sizeof(G) - 1)], col, 1);
                }
            }
            break;
        }
        case FX_FIREWORKS: {
            // five bursts taking turns: a spark rises, then bursts into a ring that falls and fades
            const float P = 2.6f;
            for (int j = 0; j < 5; j++) {
                float tt = t + j * P / 5;
                int k = (int)(tt / P);
                float p = tt / P - k;
                int s = (k % 97) * 13 + j * 7;
                float x0 = (.12f + .76f * fx_rnd(s + 1)) * W, y0 = (.1f + .35f * fx_rnd(s + 2)) * H;
                uint32_t c = (k + j) % 2 ? c0 : c1;
                if (p < .2f) { float q = p / .2f; fx_add(FXK_DOT, x0, H - (H - y0) * (1 - (1 - q) * (1 - q)), 5, c2, .7f); continue; }
                float e = (p - .2f) / .8f, f = powf(1 - e, 1.6f), ex = 1 - (1 - e) * (1 - e) * (1 - e);
                for (int i = 0; i < 32; i++) {
                    float ang = i / 32.0f * 6.283f + fx_rnd(s + i + 3) * .3f, r = (60 + 55 * fx_rnd(s + i + 40)) * ex;
                    float x = x0 + cosf(ang) * r, y = y0 + sinf(ang) * r + 38 * e * e;
                    uint32_t cc = i % 5 ? c : c2;
                    fx_add(FXK_DOT, x, y, 6, cc, .85f * f);
                    fx_add(FXK_SQUARE, x, y, 2, cc, .95f * f);
                }
            }
            break;
        }
        case FX_HEARTS:
            for (int i = 0, n = FXN(16000); i < n; i++) {
                float z = .35f + fx_rnd(i) * .65f, s = 6 + 12 * z;
                float y = H + s - fx_wrap(fx_rnd(i + 2) * (H + 2 * s) + t * (10 + 22 * z), H + 2 * s);
                float x = fx_rnd(i + 1) * W + sinf(t * (.5f + .5f * fx_rnd(i + 3)) + i * 1.3f) * 18;
                uint32_t c = i % 3 ? c0 : c1;
                if (z > .85f) fx_add(FXK_DOT, x, y, s * 2.2f, c, .25f * z);
                fx_add(FXK_HEART, x, y, s, c, .2f + .45f * z);
            }
            break;
        case FX_LEAVES:
            for (int i = 0, n = FXN(9000); i < n; i++) {
                float z = .3f + fx_rnd(i) * .7f, s = 5 + 9 * z;
                float y = fx_wrap(fx_rnd(i + 2) * (H + 40) + t * (18 + 30 * z), H + 40) - 20;
                float x = fx_wrap(fx_rnd(i + 1) * W + sinf(t * (.5f + .6f * fx_rnd(i + 3)) + i) * 40 * z + t * 10, W);
                if (g_fx_n >= FX_MAX) break;
                fx_add(FXK_LEAF, x, y, s, i % 3 ? c0 : c1, .3f + .5f * z);
                g_fx[g_fx_n - 1].x2 = t * (.8f + 1.2f * fx_rnd(i + 4)) + i;                          // spin
                g_fx[g_fx_n - 1].y2 = .45f + .55f * fabsf(cosf(t * (1 + fx_rnd(i + 5)) + i));      // tumble
            }
            break;
        case FX_EMBERS:
            for (int i = 0, n = FXN(9000); i < n; i++) {
                float z = .3f + fx_rnd(i) * .7f;
                float y = H + 10 - fx_wrap(fx_rnd(i + 2) * (H + 20) + t * (25 + 45 * z), H + 20);
                float x = fx_rnd(i + 1) * W + sinf(t * (.7f + .8f * fx_rnd(i + 3)) + i * 2.3f) * (20 + 20 * z);
                float fk = .6f + .4f * sinf(t * (6 + 6 * fx_rnd(i + 4)) + i), hy = y / H;
                float al = (.45f + .55f * z) * fk * (.35f + .65f * (hy < 0 ? 0 : hy > 1 ? 1 : hy));
                fx_add(FXK_DOT, x, y, 6 + 10 * z, i % 4 ? c0 : c1, .6f * al);
                fx_add(FXK_SQUARE, x, y, 1.5f + 1.5f * z, c2, .9f * al);
            }
            break;
        case FX_CLOVERS:
            if (!(g_mask_ready & 1)) masks_make(1);
            for (int i = 0, n = FXN(11000); i < n; i++) {
                float z = .3f + fx_rnd(i) * .7f, s = 9 + 11 * z, al = .3f + .5f * z;
                float y = fx_wrap(fx_rnd(i + 2) * (H + 60) + t * (16 + 26 * z), H + 60) - 30;
                float x = fx_wrap(fx_rnd(i + 1) * W + sinf(t * (.4f + .5f * fx_rnd(i + 3)) + i) * 30 * z + t * 6, W);
                if (i % 6 == 0) {               // a lucky gold coin, glinting now and then
                    float tw = .5f + .5f * sinf(t * 3 + i);
                    fx_add(FXK_DOT, x, y, s * 1.6f, c1, .3f * tw);
                    fx_add(FXK_CIRCLE, x, y, s * .5f, c1, al + .15f);
                    if (tw > .85f) fx_add(FXK_SQUARE, x - s * .28f, y - s * .62f, 2, 0xFFFFFF, (tw - .85f) * 5);
                    continue;
                }
                float rt = t * (.5f + .8f * fx_rnd(i + 4)) * (i % 2 ? 1 : -1) + i;
                fx_mask(MK_CLOVER + ((int)(fx_wrap(rt, 6.2831853f) / 6.2831853f * 32) & 31), x, y, s, c0, al);
            }
            break;
        case FX_SPOOKY: {
            if ((g_mask_ready & 6) != 6) masks_make(6);
            fx_add(FXK_DOT, W * .84f, H * .2f, 170, c2, .14f);       // the moon
            fx_add(FXK_CIRCLE, W * .84f, H * .2f, 50, c2, .28f);
            int np = (int)(area / 150000 + .5f), nbat = (int)(area / 60000 + .5f);
            for (int i = 0; i < (np < 3 ? 3 : np); i++) {             // jack-o'-lanterns floating up
                float z = .4f + fx_rnd(i + 50) * .6f, r = 16 + 14 * z;
                float y = H + 2 * r - fx_wrap(fx_rnd(i + 52) * (H + 4 * r) + t * (8 + 8 * z), H + 4 * r);
                float x = fx_rnd(i + 51) * W + sinf(t * .5f + i * 2.1f) * 20;
                float fk = .75f + .25f * sinf(t * 9 + i * 3) * sinf(t * 5.3f + i);
                fx_add(FXK_DOT, x, y, r * 3, c0, .22f * fk);
                fx_mask(MK_PBODY, x, y, r, c0, .75f + .2f * z);
                fx_mask(MK_PSTEM, x, y, r, 0x4C8C3C, .9f);
                fx_mask(MK_PFACE, x, y, r, 0xFFD54A, .85f * fk);
            }
            for (int i = 0; i < (nbat < 4 ? 4 : nbat); i++) {          // bats, flapping
                float z = .35f + fx_rnd(i + 60) * .65f, bw = 18 + 22 * z, dir = i % 2 ? 1 : -1;
                float x = fx_wrap(fx_rnd(i + 61) * (W + 200) + dir * t * (40 + 50 * z), W + 200) - 100;
                float y = (.08f + .5f * fx_rnd(i + 62)) * H + sinf(t * (.7f + .5f * fx_rnd(i + 63)) + i) * 25;
                float ph = fx_wrap(t * (7 + 4 * fx_rnd(i + 64)) + i, 6.2831853f);
                int fr = (int)(ph / 6.2831853f * 8) & 7;
                fx_mask(MK_BATRIM + fr, x, y, bw, c2, .22f);              // black, with a faint rim of light
                fx_mask(MK_BAT + fr, x, y, bw, 0x08060A, .94f);
                (void)z;
            }
            break;
        }
        case FX_HARVEST: {
            // maple leaves and acorns tumbling down, and a turkey in the corner
            if ((g_mask_ready & 56) != 56) masks_make(56);
            for (int i = 0, n = FXN(9000); i < n; i++) {
                float z = .3f + fx_rnd(i) * .7f, s = 8 + 10 * z, al = .35f + .5f * z;
                float y = fx_wrap(fx_rnd(i + 2) * (H + 60) + t * (18 + 28 * z), H + 60) - 30;
                float x = fx_wrap(fx_rnd(i + 1) * W + sinf(t * (.5f + .6f * fx_rnd(i + 3)) + i) * 40 * z + t * 8, W);
                float rt = fx_wrap(t * (.7f + 1.1f * fx_rnd(i + 4)) * (i % 2 ? 1 : -1) + i, 6.2831853f) / 6.2831853f;
                if (i % 4 == 3) {
                    int fr = (int)(rt * 16) & 15;
                    fx_mask(MK_ACORN + fr, x, y, s, 0xC8894A, al + .1f);
                    fx_mask(MK_ACAP + fr, x, y, s, 0x6B4226, al + .15f);
                } else
                    fx_mask(MK_MAPLE + ((int)(rt * 32) & 31), x, y, s, i % 3 ? c0 : c1, al);
            }
            // (on the Wii U the lists cover the corners, so it peeks over the top bar)
            float tx = W * .5f, ty = 58 + sinf(t * 1.6f) * 3, tr = 28 * 1.6f;
            fx_mask(MK_TFA, tx, ty, tr, c0, .95f);
            fx_mask(MK_TFB, tx, ty, tr, c1, .95f);
            fx_mask(MK_TBODY, tx, ty, tr, 0x7A4A2A, 1);
            fx_mask(MK_THEAD, tx, ty, tr, 0x9A6238, 1);
            fx_mask(MK_TEYE, tx, ty, tr, 0x1A1A1A, 1);
            fx_mask(MK_TBEAK, tx, ty, tr, 0xF5A623, 1);
            fx_mask(MK_TWAT, tx, ty, tr, 0xD7263D, 1);
            break;
        }
        case FX_AURORA:
            for (int b = 0; b < 3; b++) {
                g_aur_len[b] = H * (.28f + .08f * b);
                for (int s = 0; s < AUR_N; s++) {
                    float u = s * 8 / W;
                    g_aur_y[b][s] = H * (.08f + .08f * b + .07f * sinf(u * 5.5f * (1 + b * .35f) + t * .22f * (1 + b * .25f) + b * 2) +
                                         .025f * sinf(u * 19 + t * .6f + b));
                    float al = (.55f + .3f * sinf(u * 7 + t * .4f + b * 1.3f) + .2f * sinf(u * 23 - t * .8f + b));
                    al = (al < 0 ? 0 : al) * (.7f + .3f * sinf(t * .3f + b));
                    g_aur_a[b][s] = (al > 1 ? 1 : al) * .8f;
                }
            }
            break;
    }
#undef FXN
}

// The aurora's brightness at a point down a curtain (0 at the top, 1 at the bottom).
static float aur_grad(float v) {
    if (v <= 0 || v >= 1) return 0;
    if (v < .15f) return v / .15f * .95f;
    if (v < .45f) return .95f - (v - .15f) / .3f * .63f;
    return .32f * (1 - (v - .45f) / .55f);
}

// Fill the union of up to three [start, end) pieces of one row (a heart's lobes and point).
static void fill_spans(Canvas *c, int y, float *iv, int n, uint32_t col, int alpha) {
    for (int i = 0; i < n; i++)
        for (int j = i + 1; j < n; j++)
            if (iv[2 * j] < iv[2 * i]) {
                float a0 = iv[2 * i], a1 = iv[2 * i + 1];
                iv[2 * i] = iv[2 * j]; iv[2 * i + 1] = iv[2 * j + 1]; iv[2 * j] = a0; iv[2 * j + 1] = a1;
            }
    int have = 0;
    float s0 = 0, s1 = 0;
    for (int i = 0; i < n; i++) {
        if (have && iv[2 * i] <= s1) { if (iv[2 * i + 1] > s1) s1 = iv[2 * i + 1]; continue; }
        if (have) gfx_rect(c, (int)(s0 + .5f), y, (int)(s1 + .5f) - (int)(s0 + .5f), 1, col, alpha);
        s0 = iv[2 * i]; s1 = iv[2 * i + 1]; have = 1;
    }
    if (have) gfx_rect(c, (int)(s0 + .5f), y, (int)(s1 + .5f) - (int)(s0 + .5f), 1, col, alpha);
}

static void fx_draw(Canvas *c) {
    if (g_theme.effect == FX_NONE) return;
    if (g_theme.effect == FX_AURORA) {
        const uint32_t col[3] = { g_theme.accent, g_theme.accent2, g_theme.accent };
        int y1 = (int)(UI_H * .72f);
        for (int y = c->top; y < c->h && y < y1; y++) {
            // how much of each colour to add at each sample across this row, then filled in between
            int amt[3][AUR_N];
            int any = 0;
            for (int b = 0; b < 3; b++)
                for (int s = 0; s < AUR_N; s++) {
                    float k = aur_grad((y - g_aur_y[b][s]) / g_aur_len[b]) * g_aur_a[b][s];
                    amt[b][s] = (int)(k * 150);                  // a little under full strength: it adds up
                    any |= amt[b][s];
                }
            if (!any) continue;
            uint32_t *row = &c->px[y * c->w];
            for (int s = 0; s + 1 < AUR_N; s++) {
                int x0 = s * 8;
                if (x0 >= c->w) break;
                for (int b = 0; b < 3; b++) {
                    int k0 = amt[b][s], k1 = amt[b][s + 1];
                    if (!k0 && !k1) continue;
                    // two halves, each with the average of its end and the middle: smooth enough at 8 pixels
                    int km = (k0 + k1) / 2;
                    gfx_add_span(row, x0, x0 + 4, col[b], (k0 + km) / 2);
                    gfx_add_span(row, x0 + 4, x0 + 8 > c->w ? c->w : x0 + 8, col[b], (km + k1) / 2);
                }
            }
        }
        return;
    }
    for (int i = 0; i < g_fx_n; i++) {
        const FxPart *p = &g_fx[i];
        float ext = p->kind == FXK_LINE ? 0 : p->kind == FXK_GLYPH ? 14 : p->r + 2;
        float ylo = p->kind == FXK_LINE ? fminf(p->y, p->y2) - 2 : p->y - ext;
        float yhi = p->kind == FXK_LINE ? fmaxf(p->y, p->y2) + 2 : p->y + ext;
        if (yhi < c->top || ylo >= c->h) continue;                 // not in this band
        switch (p->kind) {
            case FXK_SQUARE: {
                int s = p->r < 1.4f ? 1 : 2;
                gfx_rect(c, (int)(p->x - s * .5f), (int)(p->y - s * .5f), s, s, p->col, p->a);
                break;
            }
            case FXK_CIRCLE: gfx_circle(c, p->x, p->y, p->r, p->col, p->a); break;
            case FXK_DOT: gfx_soft_dot(c, p->x, p->y, p->r, p->col, p->a); break;
            case FXK_BUBBLE:
                gfx_soft_dot(c, p->x, p->y, p->r * 1.02f, p->col, (int)(p->a * 0.05f));
                gfx_arc(c, p->x, p->y, p->r - 1, 1.5f, 0, 6.2831853f, 0, p->col, (int)(p->a * 0.42f));
                gfx_arc(c, p->x, p->y, p->r * .68f, 1.4f, 3.5f, 0.8f, 0, g_theme.text, (int)(p->a * 0.35f));
                break;
            case FXK_LINE: gfx_line(c, p->x, p->y, p->x2, p->y2, p->r, p->col, p->a); break;
            case FXK_GLYPH: {
                char str[2] = { (char)(int)p->r, 0 };
                gfx_text(c, &font_small, (int)p->x - gfx_text_width(&font_small, str) / 2,
                         (int)p->y - font_small.line_h / 2, str, p->col);
                break;
            }
            case FXK_HEART: {
                // two round lobes on a point, drawn a row at a time
                float s = p->r, lx = p->x - .32f * s, rx = p->x + .32f * s, cy = p->y - .28f * s, cr = .42f * s;
                float ty = p->y - .2f * s, tip = p->y + .6f * s, hw = .74f * s;
                int y0 = (int)(cy - cr), y1 = (int)tip + 1;
                if (y0 < c->top) y0 = c->top;
                if (y1 > c->h) y1 = c->h;
                for (int yy = y0; yy < y1; yy++) {
                    float fy = yy + .5f, dy = fy - cy, iv[6];
                    int n = 0;
                    if (dy * dy < cr * cr) {
                        float hh = sqrtf(cr * cr - dy * dy);
                        iv[n * 2] = lx - hh; iv[n * 2 + 1] = lx + hh; n++;
                        iv[n * 2] = rx - hh; iv[n * 2 + 1] = rx + hh; n++;
                    }
                    if (fy >= ty && fy <= tip) {
                        float tw = hw * (tip - fy) / (tip - ty);
                        iv[n * 2] = p->x - tw; iv[n * 2 + 1] = p->x + tw; n++;
                    }
                    if (n) fill_spans(c, yy, iv, n, p->col, p->a);
                }
                break;
            }
            case FXK_LEAF: {
                // a pointed oval, spinning (x2) and tumbling (y2 squashes it)
                float s = p->r, cs = cosf(p->x2), sn = sinf(p->x2), fl = p->y2 < .2f ? .2f : p->y2;
                int y0 = (int)(p->y - s), y1 = (int)(p->y + s) + 1;
                if (y0 < c->top) y0 = c->top;
                if (y1 > c->h) y1 = c->h;
                for (int yy = y0; yy < y1; yy++) {
                    float dy = yy + .5f - p->y;
                    int found = 0, first = 0, last = 0;
                    for (int xx = (int)(p->x - s); xx <= (int)(p->x + s); xx++) {
                        float dx = xx + .5f - p->x, u = dx * cs + dy * sn, v = (-dx * sn + dy * cs) / fl, k = u / s;
                        if (k > -1 && k < 1 && fabsf(v) < .45f * s * (1 - k * k)) {
                            if (!found) first = xx;
                            last = xx;
                            found = 1;
                        }
                    }
                    if (found) gfx_rect(c, first, yy, last - first + 1, 1, p->col, p->a);
                }
                break;
            }
            case FXK_MASK: {
                Canvas cc = *c;                                      // the button hints along the bottom stay clean
                if (cc.h > FOOTER_Y - 4) cc.h = FOOTER_Y - 4;
                if (cc.top < cc.h)
                    gfx_mask(&cc, g_mask[(int)p->x2], MK, MK, p->x - p->r, p->y - p->r, 2 * p->r, 2 * p->r, p->col, p->a);
                break;
            }
            case FXK_FIREFLY:
                gfx_soft_dot(c, p->x, p->y, p->r, p->col, (int)(p->a * 0.55f));
                gfx_rect(c, (int)p->x - 1, (int)p->y - 1, 2, 2, 0xFFFFFF, (int)(p->a * 0.7f));
                break;
        }
    }
}

// A soft glow just outside a rounded rect: a few faint outlines, wider and fainter.
static void soft_glow(Canvas *c, int x, int y, int w, int h, int r, uint32_t col, int strength) {
    for (int i = 1; i <= 4; i++)
        gfx_round_rect_outline(c, x - i * 2, y - i * 2, w + i * 4, h + i * 4, r + i * 2, 2, col, strength / (i + 1));
}

// ---------------------------------------------------------------- list + panel

static void draw_list(Canvas *c, App *a) {
    if (a->count == 0) {
        gfx_round_rect(c, LIST_X, LIST_Y, LIST_W, LIST_BOTTOM - LIST_Y, 20, C_SURFACE, 230);
        gfx_text_center(c, &font_bold, LIST_X + LIST_W / 2, LIST_Y + 210, "No saves found", C_TEXT);
        gfx_text_center(c, &font_body, LIST_X + LIST_W / 2, LIST_Y + 252,
                        "Play a game and save once, then press ZR to refresh.", C_MUTED);
        return;
    }
    const int step = ROW_H + ROW_GAP;
    int first = (int)floorf(M.scroll) - 1, last = (int)floorf(M.scroll) + VISIBLE_ROWS + 1;
    if (first < 0) first = 0;
    if (last > a->count - 1) last = a->count - 1;

    // 1) row backgrounds: the surface colour at 215/255 over the background, worked out once
    //    per pixel row (the background is one colour across each row), then drawn opaque
    uint32_t rowcol[UI_H];
    for (int y = c->top; y < c->h; y++) rowcol[y] = mix_col(backdrop_col(y), C_SURFACE, 216);
    for (int i = first; i <= last; i++) {
        int y = LIST_Y + (int)lroundf((i - M.scroll) * step);
        if (y + ROW_H < LIST_Y - step || y > LIST_BOTTOM + step) continue;
        gfx_round_rect_rows(c, LIST_X, y, LIST_W, ROW_H, 18, rowcol);
    }
    // 2) the highlight, gliding between rows
    int hy = LIST_Y + (int)lroundf((M.sel - M.scroll) * step);
    soft_glow(c, LIST_X, hy, LIST_W, ROW_H, 18, C_ACCENT, 90);
    gfx_round_rect(c, LIST_X, hy, LIST_W, ROW_H, 18, mix_col(C_SURFACE2, C_ACCENT, 30), 255);
    gfx_round_rect_outline(c, LIST_X, hy, LIST_W, ROW_H, 18, 3, C_ACCENT, 255);
    gfx_round_rect(c, LIST_X + 6, hy + 18, 4, ROW_H - 36, 2, C_ACCENT, 255);   // accent bar

    // 3) row contents
    for (int i = first; i <= last; i++) {
        int y = LIST_Y + (int)lroundf((i - M.scroll) * step);
        if (y + ROW_H < LIST_Y - step || y > LIST_BOTTOM + step) continue;
        Game *g = &a->games[i];
        float near = 1.0f - fminf(1.0f, fabsf(i - M.sel));   // 1 on the highlighted row
        int ts = 56 + (int)(6 * near);                       // its icon grows a little
        draw_tile(c, g, LIST_X + 22 + (62 - ts) / 2, y + (ROW_H - ts) / 2, ts, 14);

        const char *label;
        uint32_t col;
        state_text(ui_sync_state(g), &label, &col);
        if (g->local_empty && !g->hub_version) { label = "No save yet"; col = C_FAINT; }
        int chip_w = gfx_text_width(&font_small, label) + 34;

        int tx = LIST_X + 100;
        gfx_text_fit(c, &font_bold, tx, y + 9, LIST_W - 100 - chip_w - 36, g->name, C_TEXT);
        char sub[96], ago[40];
        ui_format_ago(a->now, g->local_time, ago, sizeof(ago));
        if (g->local_empty) snprintf(sub, sizeof(sub), "%s  -  no save yet", g->storage);
        else snprintf(sub, sizeof(sub), "%s  -  saved %s", g->storage, ago);
        gfx_text_fit(c, &font_body, tx, y + 44, LIST_W - 100 - chip_w - 36, sub, C_MUTED);
        chip(c, LIST_X + LIST_W - 20, y + (ROW_H - 32) / 2, label, col, 1);
    }

    // scrollbar (glides with the list)
    if (a->count > VISIBLE_ROWS) {
        int track_h = LIST_BOTTOM - LIST_Y;
        int thumb_h = track_h * VISIBLE_ROWS / a->count;
        if (thumb_h < 40) thumb_h = 40;
        int thumb_y = LIST_Y + (int)((track_h - thumb_h) * M.scroll / (a->count - VISIBLE_ROWS));
        gfx_round_rect(c, LIST_X + LIST_W + 8, LIST_Y, 4, track_h, 2, C_SURFACE2, 255);
        gfx_round_rect(c, LIST_X + LIST_W + 8, thumb_y, 4, thumb_h, 2, C_MUTED, 255);
    }
}

static int kv(Canvas *c, int x, int y, int w, const char *k, const char *v) {
    gfx_text(c, &font_body, x, y, k, C_MUTED);
    gfx_text_right(c, &font_body, x + w, y, v, C_TEXT);
    return y + 38;
}

static void action_button(Canvas *c, int x, int y, int w, const char *btn, const char *label,
                          int primary, int enabled, int up) {
    int h = 58;
    uint32_t fg = enabled ? (primary ? 0xFFFFFF : C_TEXT) : C_FAINT;
    if (primary && enabled) gfx_round_rect(c, x, y, w, h, 16, C_ACCENT, 255);
    else {
        gfx_round_rect(c, x, y, w, h, 16, C_SURFACE2, 255);
        gfx_round_rect_outline(c, x, y, w, h, 16, 2, C_BORDER, 255);
    }
    (void)up;
    int bx = x + 26, by = y + h / 2;
    gfx_circle(c, bx, by, 13, primary && enabled ? 0x456FD6 : C_SURFACE, 255);
    gfx_text(c, &font_small, bx - gfx_text_width(&font_small, btn) / 2, by - font_small.line_h / 2, btn, fg);
    int tw = gfx_text_width(&font_body, label);
    int tx = x + 44 + (w - 44 - 10 - tw) / 2;
    gfx_text(c, &font_body, tx, y + (h - font_body.line_h) / 2, label, fg);
}

// A soft, blurred wash of the game's icon colours across the top of the panel.
// Worked out once per game and then just copied, so moving through the list stays quick.
#define GLOW_MAX_W 480
#define GLOW_MAX_H 220
#define GLOW_SKIP 0u               // outside the rounded corner: leave the panel as it is
static uint32_t g_glow[GLOW_MAX_W * GLOW_MAX_H];
static const void *g_glow_key;
static int g_glow_w, g_glow_h;

static void glow_render(const Game *g, int w, int h, int radius) {
    enum { N = 6 };
    unsigned grid[N][N][3];
    for (int gy = 0; gy < N; gy++)
        for (int gx = 0; gx < N; gx++) {
            unsigned r = 0, gg = 0, b = 0, n = 0;
            for (int j = gy * 64 / N; j < (gy + 1) * 64 / N; j++)
                for (int i = gx * 64 / N; i < (gx + 1) * 64 / N; i++) {
                    unsigned p = g->icon[j * 64 + i];
                    r += (p >> 16) & 255; gg += (p >> 8) & 255; b += p & 255; n++;
                }
            grid[gy][gx][0] = r / n; grid[gy][gx][1] = gg / n; grid[gy][gx][2] = b / n;
        }
    // Whole-number maths, and each row's 6 column colours blended with the panel once: this
    // used to take ~20 ms (floats for every channel of every pixel), enough to drop a frame
    // each time the selection moved to a new game. Now it's a couple of milliseconds.
    const uint32_t base = C_SURFACE;
    static int xs0[GLOW_MAX_W], xst[GLOW_MAX_W];
    for (int px = 0; px < w; px++) {
        int fx = px * (N - 1) * 256 / w;
        int x0 = fx >> 8; if (x0 > N - 2) x0 = N - 2;
        xs0[px] = x0; xst[px] = fx - x0 * 256;              // 0..256
    }
    for (int py = 0; py < h; py++) {
        int fy = py * (N - 1) * 256 / h;
        int y0 = fy >> 8; if (y0 > N - 2) y0 = N - 2;
        int ty = fy - y0 * 256;
        int alpha = 120 - py * 120 / h;                     // fades out downwards
        int col[N][3];
        for (int gx = 0; gx < N; gx++)
            for (int ch = 0; ch < 3; ch++) {
                int v = ((int)grid[y0][gx][ch] * (256 - ty) + (int)grid[y0 + 1][gx][ch] * ty) >> 8;
                int dst = (base >> (16 - ch * 8)) & 255;
                col[gx][ch] = (v * alpha + dst * (255 - alpha)) / 255;
            }
        int dy = py < radius ? radius - py : 0;
        uint32_t *row = &g_glow[py * w];
        for (int px = 0; px < w; px++) {
            if (dy) {
                int dx = px < radius ? radius - px : (px >= w - radius ? px - (w - radius - 1) : 0);
                if (dx && dx * dx + dy * dy > radius * radius) { row[px] = GLOW_SKIP; continue; }
            }
            const int x0 = xs0[px], t = xst[px];
            const int *a = col[x0], *b = col[x0 + 1];
            uint32_t r = (uint32_t)((a[0] * (256 - t) + b[0] * t) >> 8);
            uint32_t g2 = (uint32_t)((a[1] * (256 - t) + b[1] * t) >> 8);
            uint32_t bl = (uint32_t)((a[2] * (256 - t) + b[2] * t) >> 8);
            row[px] = GFX_PX((r << 16) | (g2 << 8) | bl);
        }
    }
}

void ui_forget_icons(void) {
    g_glow_key = NULL;
    for (int k = 0; k < TILE_SLOTS; k++) g_tiles[k].key = NULL;
}

static void icon_glow(Canvas *c, const Game *g, int x, int y, int w, int h, int radius) {
    if (!g->icon || w > GLOW_MAX_W || h > GLOW_MAX_H) return;
    if (g_glow_key != g->icon || g_glow_w != w || g_glow_h != h) {
        if (ui_lock) ui_lock();
        if (g_glow_key != g->icon || g_glow_w != w || g_glow_h != h) {
            glow_render(g, w, h, radius);
            g_glow_key = g->icon; g_glow_w = w; g_glow_h = h;
        }
        if (ui_unlock) ui_unlock();
    }
    for (int py = 0; py < h; py++) {
        int yy = y + py;
        if (yy < c->top || yy >= c->h) continue;
        const uint32_t *src = &g_glow[py * w];
        uint32_t *dst = &c->px[yy * c->w];
        for (int px = 0; px < w; px++) {
            int xx = x + px;
            if ((unsigned)xx < (unsigned)c->w && src[px] != GLOW_SKIP) dst[xx] = src[px];
        }
    }
}

static void draw_panel(Canvas *c, App *a) {
    int x = PANEL_X, y = LIST_Y, w = PANEL_W, h = LIST_BOTTOM - LIST_Y;
    for (int i = 3; i >= 1; i--)   // soft drop shadow (none drawn where the panel will cover it)
        gfx_round_rect_around(c, x - i, y + i * 3, w + i * 2, h, 20 + i, 0x000000, 34, x, y + 30, w, h - 60);
    gfx_round_rect(c, x, y, w, h, 20, C_SURFACE, 255);
    gfx_round_rect_outline(c, x, y, w, h, 20, 1, 0xFFFFFF, 18);
    if (a->count == 0) return;
    Game *g = &a->games[a->sel];
    int px = x + 28, pw = w - 56;
    if (g->icon) icon_glow(c, g, x, y, w, 210, 20);
    else for (int i = 0; i < 10; i++)   // no icon: a soft wash of the tile's colour instead
        gfx_round_rect(c, x, y, w, 210 - i * 19, 20, tile_color(g->title_id), 9);
    // the details rise into place when you move to another game
    y += (int)(10 * (1 - ease_out(since(a, M.sel_ms) / 200.0f)));

    for (int i = 3; i >= 1; i--) gfx_round_rect(c, px - i, y + 24 + i * 2, 88 + i * 2, 88, 22, 0x000000, 40);
    draw_tile(c, g, px, y + 24, 88, 22);
    gfx_text(c, &font_small, px + 108, y + 32, g->title_id, C_MUTED);
    const char *label;
    uint32_t col;
    SyncState st = ui_sync_state(g);
    state_text(st, &label, &col);
    if (g->local_empty && !g->hub_version) { label = "No save yet"; col = C_FAINT; }
    chip(c, px + 108, y + 66, label, col, 0);

    // name: up to two lines under the tile
    int yy = y + 124;
    if (gfx_text_wrap(NULL, &font_bold, 0, 0, pw, g->name, 0) > 2 * (font_bold.line_h + 4))
        gfx_text_fit(c, &font_bold, px, yy, pw, g->name, C_TEXT);
    else
        gfx_text_wrap(c, &font_bold, px, yy, pw, g->name, C_TEXT);
    yy = y + 212;

    char buf[96], ago[40];
    gfx_text(c, &font_small, px, yy, "ON THIS CONSOLE", C_MUTED);
    yy += 30;
    ui_format_ago(a->now, g->local_time, ago, sizeof(ago));
    yy = kv(c, px, yy, pw, "Last saved", g->local_empty ? "No save yet" : ago) - 4;
    yy = kv(c, px, yy, pw, "Storage", g->storage) - 4;
    gfx_rect(c, px, yy + 4, pw, 1, C_BORDER, 255);
    yy += 20;
    gfx_text(c, &font_small, px, yy, "ON THE HUB", C_MUTED);
    yy += 30;
    if (g->hub_version) {
        ui_format_ago(a->now, g->hub_time, ago, sizeof(ago));
        yy = kv(c, px, yy, pw, "Uploaded", ago) - 4;
        if (st == ST_SENT_TO_YOU) {
            snprintf(buf, sizeof(buf), "%s (v%d)", g->hub_device, g->hub_version);
            yy = kv(c, px, yy, pw, "Sent by", buf) - 4;
        } else {
            snprintf(buf, sizeof(buf), "v%d from %s", g->hub_version, g->hub_device);
            yy = kv(c, px, yy, pw, "Version", buf) - 4;
        }
    } else {
        gfx_text(c, &font_body, px, yy, a->hub_state == HUB_ONLINE ? "Not uploaded yet" : "Hub not connected", C_MUTED);
    }

    int by = y + h - 24 - 58;
    int hub_ok = a->hub_state == HUB_ONLINE;
    const char *what;
    SmartAction sa = ui_smart_action(g);
    switch (sa) {
        case SMART_DOWNLOAD: what = "Sync  (download)"; break;
        case SMART_UPLOAD:   what = "Sync  (upload)"; break;
        case SMART_CHOOSE:   what = "Choose which save"; break;
        default:             what = g->local_empty && !g->hub_version ? "Play it and save first" : "Already in sync"; break;
    }
    action_button(c, px, by, pw, "A", hub_ok ? what : "Hub not connected", sa != SMART_NONE, hub_ok && sa != SMART_NONE, 0);
}

// ---------------------------------------------------------------- overlays

// Pop-ups fade the screen behind them and rise into place as they open.
static float g_open = 1;   // 0..1, how far the current pop-up has opened (set each frame)
static void dim(Canvas *c) { gfx_rect(c, 0, 0, UI_W, UI_H, 0x000000, (int)(170 * g_open)); }

int ui_animating(const App *a) {
    if (a->view == VIEW_BUSY || a->hub_state == HUB_CHECKING) return 1;
    if (g_theme.effect != FX_NONE) return 1;          // an animated background keeps moving
    if (motion_busy(a)) return 1;
    if (M.init && since(a, M.view_ms) < 260) return 1;
    if (M.init && a->view == VIEW_LIST && since(a, M.sel_ms) < 220) return 1;
    if (a->view == VIEW_MESSAGE && since(a, a->msg_start) < MSG_ANIM_MS) return 1;
    if (a->toast_start && a->toast[0] && since(a, a->toast_start) < TOAST_MS + 50) return 1;
    return 0;
}

static void card(Canvas *c, int w, int h, int *ox, int *oy) {
    int x = (UI_W - w) / 2, y = (FOOTER_Y - h) / 2 + 10 + (int)(30 * (1 - g_open));
    for (int i = 4; i >= 1; i--)   // soft shadow
        gfx_round_rect(c, x - i * 2, y + i * 4, w + i * 4, h, 24 + i * 2, 0x000000, 30);
    gfx_round_rect(c, x, y, w, h, 24, C_SURFACE, 255);
    gfx_round_rect_outline(c, x, y, w, h, 24, 2, C_BORDER, 255);
    *ox = x; *oy = y;
}

static void draw_confirm(Canvas *c, App *a) {
    dim(c);
    int w = 680;
    int body_h = gfx_text_wrap(NULL, &font_body, 0, 0, w - 80, a->dlg_body, 0);
    int h = 40 + 56 + 20 + body_h + 40 + 58 + 40;
    int x, y;
    card(c, w, h, &x, &y);
    int up = a->pending != ACT_DOWNLOAD && a->pending != ACT_UPDATE;
    uint32_t ic = a->pending == ACT_FORCE_UPLOAD ? C_AMBER : C_ACCENT;
    gfx_circle(c, x + 64, y + 68, 28, ic, 40);
    if (a->pending == ACT_FORCE_UPLOAD) {
        gfx_line(c, x + 64, y + 54, x + 64, y + 72, 4, ic, 255);
        gfx_circle(c, x + 64, y + 82, 3, ic, 255);
    } else {
        arrow(c, x + 64, y + 68, up, ic);
    }
    gfx_text(c, &font_title, x + 108, y + 46, a->dlg_title, C_TEXT);
    gfx_text_wrap(c, &font_body, x + 40, y + 124, w - 80, a->dlg_body, C_MUTED);
    int by = y + h - 40 - 58;
    int bw = (w - 80 - 16) / 2;
    // primary
    gfx_round_rect(c, x + 40, by, bw, 58, 16, C_ACCENT, 255);
    button_glyph(c, x + 40 + 34, by + 29, "A");
    gfx_text_center(c, &font_bold, x + 40 + bw / 2 + 16, by + (58 - font_bold.line_h) / 2, a->dlg_ok, 0xFFFFFF);
    // cancel
    gfx_round_rect(c, x + 56 + bw, by, bw, 58, 16, C_SURFACE2, 255);
    gfx_round_rect_outline(c, x + 56 + bw, by, bw, 58, 16, 2, C_BORDER, 255);
    button_glyph(c, x + 56 + bw + 34, by + 29, "B");
    gfx_text_center(c, &font_bold, x + 56 + bw + bw / 2 + 16, by + (58 - font_bold.line_h) / 2, "Cancel", C_TEXT);
}

static void draw_busy(Canvas *c, App *a) {
    dim(c);
    int x, y, w = 600, h = 200;
    card(c, w, h, &x, &y);
    // spinner: a comet-tail arc that turns smoothly and gently stretches and shrinks
    {
        float t = (float)(a->ms % 1000) / 1000.0f;
        float grow = (float)(a->ms % 1600) / 1600.0f;
        float sweep = 1.6f + 2.4f * (0.5f - 0.5f * cosf(grow * 6.2831853f));
        float head = t * 6.2831853f;
        gfx_arc(c, x + 70, y + 76, 20, 6, 0, 6.2831853f, 0, C_SURFACE2, 255);   // track
        gfx_arc(c, x + 70, y + 76, 20, 6, head - sweep, sweep, 0.6f, C_ACCENT, 255);
    }
    gfx_text_fit(c, &font_bold, x + 120, y + 60, w - 160, a->busy_text, C_TEXT);
    int bx = x + 40, by = y + 136, bw = w - 80;
    gfx_round_rect(c, bx, by, bw, 12, 6, C_SURFACE2, 255);
    if (a->busy_progress >= 0) {
        int fw = bw * a->busy_progress / 100;
        if (fw > 12) gfx_round_rect(c, bx, by, fw, 12, 6, C_ACCENT, 255);
    } else {
        // a segment that glides across, easing in and out at the ends
        float p = (float)(a->ms % 1400) / 1400.0f;
        float e = p < 0.5f ? 4 * p * p * p : 1 - powf(-2 * p + 2, 3) / 2;
        int seg = bw / 3, off = (int)(e * (bw + seg)) - seg;
        int sx = bx + (off < 0 ? 0 : off), ex = bx + off + seg;
        if (ex > bx + bw) ex = bx + bw;
        if (ex - sx > 12) gfx_round_rect(c, sx, by, ex - sx, 12, 6, C_ACCENT, 255);
    }
}

static void draw_message(Canvas *c, App *a) {
    dim(c);
    int w = 640;
    int body_h = gfx_text_wrap(NULL, &font_body, 0, 0, w - 80, a->msg_body, 0);
    int h = 200 + body_h + 98;
    int x, y;
    card(c, w, h, &x, &y);
    uint32_t col = a->msg_ok ? C_GREEN : C_RED;
    // The badge pops in, a ring draws around it, then the check (or cross) draws itself
    // stroke by stroke, and a faint halo ripples out once.
    float ms = since(a, a->msg_start);
    float cx = x + w / 2, cy = y + 76;
    float pop = ease_out_back(ms / 320.0f);
    if (pop < 0.02f) pop = 0.02f;
    float halo = clamp01((ms - 250) / 650.0f);
    if (halo > 0 && halo < 1) gfx_arc(c, cx, cy, 40 + 26 * ease_out(halo), 3, 0, 6.2831853f, 0, col, (int)(90 * (1 - halo)));
    gfx_circle(c, cx, cy, 40 * pop, col, 40);
    float ring = ease_out((ms - 60) / 420.0f);
    if (ring > 0) gfx_arc(c, cx, cy, 40 * pop, 4, -1.5707963f, ring * 6.2831853f, 0, col, 255);
    float draw = clamp01((ms - 220) / 300.0f);
    float s1 = clamp01(draw / 0.4f), s2 = clamp01((draw - 0.4f) / 0.6f);
    if (a->msg_ok) {
        float s = 16;   // check: short stroke down, then long stroke up
        float ax = cx - s, ay = cy, bx = cx - s / 3, by2 = cy + s * 2 / 3, ex = cx + s, ey = cy - s * 2 / 3;
        if (s1 > 0) gfx_line(c, ax, ay, ax + (bx - ax) * s1, ay + (by2 - ay) * s1, 5, col, 255);
        if (s2 > 0) gfx_line(c, bx, by2, bx + (ex - bx) * s2, by2 + (ey - by2) * s2, 5, col, 255);
    } else {
        float s = 13;
        if (s1 > 0) gfx_line(c, cx - s, cy - s, cx - s + 2 * s * s1, cy - s + 2 * s * s1, 5, col, 255);
        if (s2 > 0) gfx_line(c, cx + s, cy - s, cx + s - 2 * s * s2, cy - s + 2 * s * s2, 5, col, 255);
    }
    gfx_text_center(c, &font_title, x + w / 2, y + 128, a->msg_title, C_TEXT);
    int bh = 0;
    // centred wrapped body: draw line by line using wrap into left-aligned block
    bh = gfx_text_wrap(c, &font_body, x + 40, y + 186, w - 80, a->msg_body, C_MUTED);
    (void)bh;
    int by = y + h - 40 - 58;
    gfx_round_rect(c, x + 40, by, w - 80, 58, 16, C_SURFACE2, 255);
    gfx_round_rect_outline(c, x + 40, by, w - 80, 58, 16, 2, C_BORDER, 255);
    button_glyph(c, x + 40 + 34, by + 29, "A");
    gfx_text_center(c, &font_bold, x + w / 2, by + (58 - font_bold.line_h) / 2, "OK", C_TEXT);
}

// Settings: a plain menu. Each row says what it is and what it's set to; A opens it.
static void draw_settings_menu(Canvas *c, App *a) {
    int rise = (int)(24 * (1 - g_open));
    int x = LIST_X, y = LIST_Y + rise, w = UI_W - 80;
    char hub[80], perf[8], about[64];
    snprintf(hub, sizeof(hub), "%s", a->hub_addr[0] ? a->hub_addr : "Not set");
    snprintf(perf, sizeof(perf), "%s", a->perf ? "On" : "Off");
    snprintf(about, sizeof(about), "SaveRelay %s", a->version ? a->version : "");
    struct { const char *title, *sub, *value; } rows[SET_COUNT] = {
        { "Hub address", "The SaveRelay Hub on your PC that keeps your saves", hub },
        { "Find hub automatically", "Search your Wi-Fi for the hub", "" },
        { "Theme", "Colours, background pattern and corners", g_theme.name },
        { "What's new", "Every version and what changed", "" },
        { "Report a problem", "A QR code to the bug report form", "" },
        { "Performance numbers", "Show how long each frame takes to draw", perf },
        { "About", "Fan-made, vibecoded with AI", about },
    };
    const int rh = 70, gap = 4;
    for (int i = 0; i < SET_COUNT; i++) {
        int ry = y + i * (rh + gap), sel = i == a->set_sel;
        gfx_round_rect(c, x, ry, w, rh, 14, sel ? C_SURFACE2 : C_SURFACE, 255);
        if (sel) {
            gfx_round_rect_outline(c, x, ry, w, rh, 14, 2, C_ACCENT, 255);
            gfx_round_rect(c, x + 8, ry + 18, 4, rh - 36, 2, C_ACCENT, 255);
        }
        gfx_text(c, &font_bold, x + 30, ry + 8, rows[i].title, C_TEXT);
        gfx_text_fit(c, &font_small, x + 30, ry + 40, w - 460, rows[i].sub, C_MUTED);
        int vx = x + w - 30;
        if (i != SET_ABOUT && i != SET_PERF) {                       // a chevron: opens something
            gfx_line(c, vx - 8, ry + rh / 2 - 9, vx, ry + rh / 2, 3, sel ? C_ACCENT : C_FAINT, 255);
            gfx_line(c, vx - 8, ry + rh / 2 + 9, vx, ry + rh / 2, 3, sel ? C_ACCENT : C_FAINT, 255);
            vx -= 28;
        }
        if (i == SET_PERF) {                                        // an on/off switch
            int sw = 56, sh = 30, sx = vx - sw, sy = ry + (rh - sh) / 2;
            gfx_round_rect(c, sx, sy, sw, sh, 15, a->perf ? C_ACCENT : C_BORDER, 255);
            gfx_round_rect(c, a->perf ? sx + sw - 27 : sx + 3, sy + 3, 24, 24, 12, 0xFFFFFF, 255);
            vx = sx - 16;
        }
        if (rows[i].value[0] && i != SET_PERF) {
            int tw = gfx_text_width(&font_body, rows[i].value);
            if (i == SET_HUB) {                                     // a dot: connected or not
                int ok = a->hub_state == HUB_ONLINE;
                gfx_circle(c, vx - tw - 18, ry + rh / 2, 6, ok ? C_GREEN : 0xF87171, 255);
            }
            gfx_text(c, &font_body, vx - tw, ry + (rh - font_body.line_h) / 2, rows[i].value, C_MUTED);
        }
    }
}

static void draw_settings(Canvas *c, App *a) {
    int x = LIST_X, y = LIST_Y, w = UI_W - 80, h = FOOTER_Y - LIST_Y - 20;
    gfx_round_rect(c, x, y, w, h, 20, C_SURFACE, 255);
    gfx_text(c, &font_title, x + 40, y + 34, "Hub address", C_TEXT);
    gfx_text(c, &font_body, x + 40, y + 88,
             "The IP and port shown in the SaveRelay Hub window on your PC.", C_MUTED);

    // digits: 3.3.3.3 : 4
    const char *d = a->edit_digits;
    int gx = x + 40, gy = y + 160;
    int cell = 46, gap = 6;
    for (int i = 0; i < 16; i++) {
        if (i == 3 || i == 6 || i == 9) {
            gfx_text(c, &font_huge, gx + 2, gy + 6, ".", C_FAINT);
            gx += 26;
        }
        if (i == 12) {
            gfx_text(c, &font_huge, gx + 6, gy + 2, ":", C_FAINT);
            gx += 34;
        }
        int sel = (i == a->edit_cursor);
        gfx_round_rect(c, gx, gy, cell, 76, 12, sel ? C_ACCENT : C_SURFACE2, sel ? 255 : 255);
        char s[2] = { d[i], 0 };
        int tw = gfx_text_width(&font_huge, s);
        gfx_text(c, &font_huge, gx + (cell - tw) / 2, gy + (76 - font_huge.line_h) / 2, s, sel ? 0xFFFFFF : C_TEXT);
        if (sel) {
            // little up/down carets
            gfx_line(c, gx + cell / 2 - 8, gy - 10, gx + cell / 2, gy - 18, 3, C_ACCENT, 255);
            gfx_line(c, gx + cell / 2 + 8, gy - 10, gx + cell / 2, gy - 18, 3, C_ACCENT, 255);
            gfx_line(c, gx + cell / 2 - 8, gy + 86, gx + cell / 2, gy + 94, 3, C_ACCENT, 255);
            gfx_line(c, gx + cell / 2 + 8, gy + 86, gx + cell / 2, gy + 94, 3, C_ACCENT, 255);
        }
        gx += cell + gap;
    }

    int ty = y + 300;
    gfx_rect(c, x + 40, ty, w - 80, 1, C_BORDER, 255);
    ty += 26;
    gfx_text(c, &font_small, x + 40, ty, "TIPS", C_FAINT);
    ty += 34;
    gfx_text(c, &font_body, x + 40, ty, "Up / Down changes a digit, Left / Right moves between digits.", C_TEXT);
    ty += 40;
    gfx_text(c, &font_body, x + 40, ty, "Press Y to search your network for the hub automatically.", C_TEXT);
    ty += 40;
    gfx_text(c, &font_body, x + 40, ty, "Press A to save and connect, or B to go back without changing it.", C_TEXT);
}

// ---------------------------------------------------------------- report a problem
// A QR code to SaveRelay's bug report form: scan it with a phone and the form opens with
// "Wii U" already filled in. Nothing is sent from the Wii U itself.
#if __has_include("report_qr.h")
#include "report_qr.h"
#endif

static void draw_report(Canvas *c, App *a) {
    dim(c);
    int w = 980, h = 470;
    int x = (UI_W - w) / 2, y = (FOOTER_Y - h) / 2 + 10 + (int)(30 * (1 - g_open));
    for (int i = 4; i >= 1; i--)
        gfx_round_rect(c, x - i * 2, y + i * 4, w + i * 4, h, 24 + i * 2, 0x000000, 30);
    gfx_round_rect(c, x, y, w, h, 24, C_SURFACE, 255);
    gfx_round_rect_outline(c, x, y, w, h, 24, 1, C_BORDER, 255);

    int qs = 320, qx = x + 40, qy = y + 110;   // QR area (white, with a quiet zone)
    gfx_round_rect(c, qx, qy, qs, qs, 16, 0xFFFFFF, 255);
#ifdef REPORT_QR_SIZE
    float cell = (qs - 40) / (float)REPORT_QR_SIZE;
    for (int r = 0; r < REPORT_QR_SIZE; r++)
        for (int k = 0; k < REPORT_QR_SIZE; k++)
            if (report_qr[r][k] == '#')
                gfx_rect(c, qx + 20 + (int)(k * cell), qy + 20 + (int)(r * cell),
                         (int)((k + 1) * cell) - (int)(k * cell), (int)((r + 1) * cell) - (int)(r * cell), 0x000000, 255);
    const char *url = REPORT_URL_SHORT;
#else
    gfx_text_center(c, &font_body, qx + qs / 2, qy + qs / 2 - 14, "(QR code missing)", 0x555555);
    const char *url = "github.com/jnsoso/SaveRelay/issues";
#endif

    int tx = qx + qs + 40, tw = w - (tx - x) - 40;
    gfx_text(c, &font_title, x + 40, y + 30, "Report a problem", C_TEXT);
    int ty = qy + 4;
    gfx_text_fit(c, &font_bold, tx, ty, tw, "Scan this with your phone", C_TEXT); ty += 44;
    gfx_text_fit(c, &font_body, tx, ty, tw, "It opens SaveRelay's bug report", C_MUTED); ty += 34;
    gfx_text_fit(c, &font_body, tx, ty, tw, "form with \"Wii U\" filled in.", C_MUTED); ty += 52;
    gfx_text(c, &font_small, tx, ty, "YOUR VERSION", C_MUTED); ty += 30;
    gfx_text_fit(c, &font_bold, tx, ty, tw, a->version, C_TEXT); ty += 52;
    gfx_text(c, &font_small, tx, ty, "OR GO TO", C_MUTED); ty += 30;
    gfx_text_fit(c, &font_body, tx, ty, tw, url, C_TEXT);
}

// ---------------------------------------------------------------- what's new
// Versions down the left, the selected version's changes on the right, grouped into
// New / Improved / Fixed with coloured tags. Left/Right picks a version, Up/Down scrolls.
#define WN_X       40
#define WN_SIDE_W  250
#define WN_CX      (WN_X + WN_SIDE_W + 16)
#define WN_CW      (UI_W - 40 - WN_CX)
#define WN_TOP     LIST_Y
#define WN_H       (FOOTER_Y - LIST_Y - 20)
#define WN_ROWS_Y  (WN_TOP + 132)
#define WN_ROWS_B  (WN_TOP + WN_H - 24)

static uint32_t wn_colour(char cat) {
    return cat == 'N' ? C_GREEN : cat == 'I' ? C_ACCENT : cat == 'F' ? C_AMBER : cat == 'R' ? C_RED : C_MUTED;
}

static int wn_row_h(const App *a, int r) {
    if (a->wn_kind[r] == 'G') return 56;
    int h = font_bold.line_h + 4;
    if (a->wn_detail[r][0])
        h += gfx_text_wrap(NULL, &font_body, 0, 0, WN_CW - 60 - 26 - 16, a->wn_detail[r], 0);
    return h + 20;
}

int ui_whatsnew_fit(const App *a, int from) {
    if (a->wn_sel >= a->wn_count) return 0;
    int r0 = a->wn_first[a->wn_sel] + from, r1 = a->wn_first[a->wn_sel + 1];
    int y = WN_ROWS_Y, n = 0;
    for (int r = r0; r < r1; r++) {
        int h = wn_row_h(a, r);
        if (y + h > WN_ROWS_B && n) break;
        y += h; n++;
    }
    return n;
}

int ui_whatsnew_parse(App *a, const char *t) {
    a->wn_count = 0; a->wn_sel = 0; a->wn_scroll = 0;
    int rows = 0;
    char cat = 'O';
    while (t && *t) {
        const char *end = strchr(t, '\n');
        size_t len = end ? (size_t)(end - t) : strlen(t);
        char line[400];
        if (len >= sizeof(line)) len = sizeof(line) - 1;
        memcpy(line, t, len); line[len] = 0;
        t = end ? end + 1 : NULL;
        char *f1 = strchr(line, '\t');
        if (!f1 || f1 != line + 1) continue;
        *f1++ = 0;
        char *f2 = strchr(f1, '\t');
        if (f2) *f2++ = 0;
        if (line[0] == 'V') {
            if (a->wn_count >= WN_VERSIONS) break;
            int v = a->wn_count++;
            snprintf(a->wn_ver[v], sizeof(a->wn_ver[v]), "%s", f1);
            snprintf(a->wn_title[v], sizeof(a->wn_title[v]), "%s", f2 ? f2 : "");
            a->wn_first[v] = rows;
        } else if (a->wn_count && rows < WN_ROWS && (line[0] == 'G' || line[0] == 'I')) {
            if (line[0] == 'G') {
                cat = !strcmp(f1, "New") ? 'N' : !strcmp(f1, "Improved") ? 'I' : !strcmp(f1, "Fixed") ? 'F'
                    : !strcmp(f1, "Removed") ? 'R' : 'O';
            }
            a->wn_kind[rows] = line[0];
            a->wn_cat[rows] = cat;
            snprintf(a->wn_text[rows], sizeof(a->wn_text[rows]), "%s", f1);
            snprintf(a->wn_detail[rows], sizeof(a->wn_detail[rows]), "%s", line[0] == 'I' && f2 ? f2 : "");
            rows++;
        }
    }
    a->wn_first[a->wn_count] = rows;
    return a->wn_count;
}

static void draw_whatsnew(Canvas *c, App *a) {
    int rise = (int)(24 * (1 - g_open));
    int top = WN_TOP + rise;
    // sidebar: the versions
    gfx_round_rect(c, WN_X, top, WN_SIDE_W, WN_H, 20, C_SURFACE, 255);
    gfx_round_rect_outline(c, WN_X, top, WN_SIDE_W, WN_H, 20, 1, C_BORDER, 255);
    gfx_text(c, &font_small, WN_X + 24, top + 18, "VERSIONS", C_FAINT);
    for (int v = 0; v < a->wn_count; v++) {
        int ry = top + 54 + v * 57, sel = v == a->wn_sel;
        if (ry + 54 > top + WN_H) break;
        if (sel) {
            gfx_round_rect(c, WN_X + 12, ry, WN_SIDE_W - 24, 54, 14, C_ACCENT, 46);
            gfx_round_rect_outline(c, WN_X + 12, ry, WN_SIDE_W - 24, 54, 14, 2, C_ACCENT, 255);
        }
        gfx_text_fit(c, &font_bold, WN_X + 28, ry + 2, WN_SIDE_W - 66, a->wn_ver[v], sel ? C_TEXT : C_MUTED);
        if (v == 0) gfx_circle(c, WN_X + WN_SIDE_W - 30, ry + 2 + font_bold.line_h / 2, 5, C_GREEN, 255);   // latest
        gfx_text_fit(c, &font_small, WN_X + 28, ry + 29, WN_SIDE_W - 56, a->wn_title[v], sel ? C_MUTED : C_FAINT);
    }

    // the selected version's changes
    gfx_round_rect(c, WN_CX, top, WN_CW, WN_H, 20, C_SURFACE, 255);
    gfx_round_rect_outline(c, WN_CX, top, WN_CW, WN_H, 20, 1, C_BORDER, 255);
    if (!a->wn_count) {
        gfx_text(c, &font_title, WN_CX + 40, top + 40, "What's new", C_TEXT);
        gfx_text(c, &font_body, WN_CX + 40, top + 100, "Couldn't load the list of changes.", C_MUTED);
        gfx_text(c, &font_body, WN_CX + 40, top + 136, "Make sure the hub is connected, then try again.", C_MUTED);
        return;
    }
    int v = a->wn_sel;
    // header band, tinted like the hub page
    gfx_round_rect(c, WN_CX + 1, top + 1, WN_CW - 2, 112, 19, C_ACCENT, 34);
    char head[48];
    snprintf(head, sizeof(head), "Version %s", a->wn_ver[v]);
    int hx = gfx_text(c, &font_title, WN_CX + 32, top + 18, head, C_TEXT);
    if (v == 0) chip(c, hx + 16, top + 24, "LATEST", C_GREEN, 0);
    gfx_text_fit(c, &font_body, WN_CX + 32, top + 70, WN_CW - 220, a->wn_title[v][0] ? a->wn_title[v] : "SaveRelay changes", C_MUTED);
    int changes = 0;
    for (int r = a->wn_first[v]; r < a->wn_first[v + 1]; r++) changes += a->wn_kind[r] == 'I';
    char cnt[24];
    snprintf(cnt, sizeof(cnt), "%d change%s", changes, changes == 1 ? "" : "s");
    int cw = gfx_text_width(&font_small, cnt) + 28;
    gfx_round_rect(c, WN_CX + WN_CW - 32 - cw, top + 68, cw, 32, 16, C_SURFACE2, 255);
    gfx_text(c, &font_small, WN_CX + WN_CW - 32 - cw + 14, top + 68 + (32 - font_small.line_h) / 2, cnt, C_TEXT);
    gfx_rect(c, WN_CX, top + 113, WN_CW, 1, C_BORDER, 255);

    int r0 = a->wn_first[v] + a->wn_scroll, r1 = a->wn_first[v + 1];
    int y = WN_ROWS_Y + rise, n = ui_whatsnew_fit(a, a->wn_scroll);
    int dx = WN_CX + 30 + 26, dw = WN_CW - 60 - 26;
    for (int r = r0; r < r0 + n; r++) {
        uint32_t col = wn_colour(a->wn_cat[r]);
        if (a->wn_kind[r] == 'G') {
            char g[40];
            int k = 0;
            for (const char *p = a->wn_text[r]; *p && k < 30; p++) g[k++] = (*p >= 'a' && *p <= 'z') ? *p - 32 : *p;
            g[k] = 0;
            int gw = gfx_text_width(&font_small, g) + 46;
            gfx_round_rect(c, WN_CX + 30, y + 10, gw, 34, 17, col, 40);
            gfx_circle(c, WN_CX + 30 + 18, y + 27, 5, col, 255);
            gfx_text(c, &font_small, WN_CX + 30 + 32, y + 10 + (34 - font_small.line_h) / 2, g, col);
            gfx_rect(c, WN_CX + 30 + gw + 14, y + 27, WN_CW - 74 - gw, 1, C_BORDER, 255);
        } else {
            gfx_circle(c, WN_CX + 38, y + font_bold.line_h / 2 + 1, 6, col, 255);
            gfx_text_fit(c, &font_bold, dx, y, dw, a->wn_text[r], C_TEXT);
            if (a->wn_detail[r][0]) {
                int dh = gfx_text_wrap(NULL, &font_body, 0, 0, dw - 16, a->wn_detail[r], 0);
                gfx_rect(c, dx, y + font_bold.line_h + 6, 2, dh - 4, col, 110);
                gfx_text_wrap(c, &font_body, dx + 16, y + font_bold.line_h + 4, dw - 16, a->wn_detail[r], C_MUTED);
            }
        }
        y += wn_row_h(a, r);
    }
    // more above / below
    if (a->wn_scroll > 0) arrow(c, WN_CX + WN_CW - 40, WN_ROWS_Y + rise + 8, 1, C_MUTED);
    if (r0 + n < r1) arrow(c, WN_CX + WN_CW - 40, top + WN_H - 30, 0, C_MUTED);
}

// ---------------------------------------------------------------- themes screen
// Every theme as a little picture of SaveRelay in its colours, three to a row.
#define TH_COLS 3
#define TH_CARD_W 384
#define TH_CARD_H 232
#define TH_GAP 24

static void theme_card(Canvas *c, const UiTheme *t, int x, int y, int sel, int in_use) {
    int pr = gfx_radius_pct;
    gfx_round_rect(c, x, y, TH_CARD_W, TH_CARD_H, 18, sel ? C_SURFACE2 : C_SURFACE, 255);
    gfx_round_rect_outline(c, x, y, TH_CARD_W, TH_CARD_H, 18, sel ? 3 : 1, sel ? C_ACCENT : C_BORDER, 255);
    // the little SaveRelay, drawn in that theme's colours and corners
    int px = x + 14, py = y + 14, pw = TH_CARD_W - 28, ph = 140;
    gfx_radius_pct = t->radius_pct;
    gfx_round_rect(c, px, py, pw, ph, 12, t->bg, 255);
    gfx_round_rect(c, px + 12, py + 12, 14, 14, 4, t->accent, 255);
    gfx_round_rect(c, px + 32, py + 15, 90, 8, 4, t->text, 255);
    gfx_round_rect(c, px + pw - 62, py + 12, 50, 14, 7, t->accent, 255);
    const uint32_t tiles[3] = { t->accent, t->accent2, t->surface2 };
    for (int i = 0; i < 3; i++) {
        int ry = py + 36 + i * 33;
        gfx_round_rect(c, px + 12, ry, pw - 24, 28, 8, t->surface, 255);
        gfx_round_rect_outline(c, px + 12, ry, pw - 24, 28, 8, i == 0 ? 2 : 1, i == 0 ? t->accent : t->border, 255);
        gfx_round_rect(c, px + 20, ry + 7, 14, 14, 4, tiles[i], 255);
        gfx_round_rect(c, px + 42, ry + 11, pw - 140, 6, 3, t->text, 220);
        gfx_round_rect(c, px + pw - 80, ry + 12, 44, 5, 2, t->muted, 255);
    }
    gfx_radius_pct = pr;
    gfx_text_fit(c, &font_bold, x + 16, y + TH_CARD_H - 74, TH_CARD_W - 32 - (in_use ? 110 : 0), t->name, C_TEXT);
    if (in_use) chip(c, x + TH_CARD_W - 14, y + TH_CARD_H - 72, "IN USE", C_GREEN, 1);
    char by[64];
    if (t->effect > FX_NONE && t->effect < FX_COUNT)    // say which animated background it has
        snprintf(by, sizeof(by), "by %s  -  %c%s", t->author, UI_EFFECTS[t->effect][0] - 32, UI_EFFECTS[t->effect] + 1);
    else
        snprintf(by, sizeof(by), "by %s", t->author);
    gfx_text_fit(c, &font_small, x + 16, y + TH_CARD_H - 38, TH_CARD_W - 32, by, C_MUTED);
}

static void draw_themes(Canvas *c, App *a) {
    int rise = (int)(24 * (1 - g_open));
    int x0 = (UI_W - (TH_COLS * TH_CARD_W + (TH_COLS - 1) * TH_GAP)) / 2, y0 = LIST_Y + 6 + rise;
    if (!a->th_count) {
        gfx_round_rect(c, 40, LIST_Y + rise, UI_W - 80, 200, 20, C_SURFACE, 255);
        gfx_text(c, &font_title, 80, LIST_Y + 40 + rise, "Themes", C_TEXT);
        gfx_text(c, &font_body, 80, LIST_Y + 100 + rise, "Couldn't load the themes. Make sure the hub is connected, then try again.", C_MUTED);
        return;
    }
    for (int k = 0; k < TH_COLS * 2; k++) {
        int i = a->th_scroll * TH_COLS + k;
        if (i >= a->th_count) break;
        int col = k % TH_COLS, row = k / TH_COLS;
        theme_card(c, &a->th[i], x0 + col * (TH_CARD_W + TH_GAP), y0 + row * (TH_CARD_H + TH_GAP),
                   i == a->th_sel, !strcmp(a->th[i].name, g_theme.name));
    }
    int rows = (a->th_count + TH_COLS - 1) / TH_COLS;
    if (a->th_scroll > 0) arrow(c, UI_W - 22, LIST_Y + 20, 1, C_MUTED);
    if (a->th_scroll + 2 < rows) arrow(c, UI_W - 22, FOOTER_Y - 30, 0, C_MUTED);
}

static void draw_sendto(Canvas *c, App *a) {
    dim(c);
    int w = 680, row_h = 72;
    int h = 40 + 56 + 16 + 40 + a->dest_count * (row_h + 8) + 30;
    int x, y;
    card(c, w, h, &x, &y);
    Game *g = a->count ? &a->games[a->sel] : NULL;
    gfx_circle(c, x + 64, y + 68, 28, C_ACCENT, 40);
    arrow(c, x + 64, y + 68, 1, C_ACCENT);
    gfx_text(c, &font_title, x + 108, y + 46, "Send to...", C_TEXT);
    if (g) gfx_text_fit(c, &font_body, x + 40, y + 116, w - 80, g->name, C_MUTED);
    int ry = y + 166;
    for (int i = 0; i < a->dest_count; i++) {
        int sel = i == a->dest_sel;
        gfx_round_rect(c, x + 40, ry, w - 80, row_h, 16, sel ? C_SURFACE2 : C_BG, 255);
        if (sel) gfx_round_rect_outline(c, x + 40, ry, w - 80, row_h, 16, 3, C_ACCENT, 255);
        // icon: cloud-ish circle for hub, screen for device, monitor for pc
        int ix = x + 80, iy = ry + row_h / 2;
        uint32_t ic = !strcmp(a->dest_kind[i], "hub") ? C_MUTED : C_ACCENT;
        gfx_circle(c, ix, iy, 20, ic, 40);
        if (!strcmp(a->dest_kind[i], "hub")) {
            gfx_circle(c, ix, iy, 8, ic, 255);
        } else if (!strcmp(a->dest_kind[i], "pc")) {
            gfx_round_rect(c, ix - 11, iy - 9, 22, 15, 3, ic, 255);
            gfx_rect(c, ix - 5, iy + 8, 10, 3, ic, 255);
        } else {
            gfx_round_rect(c, ix - 7, iy - 11, 14, 22, 3, ic, 255);
        }
        gfx_text(c, &font_bold, x + 116, ry + 10, a->dest_label[i], C_TEXT);
        const char *sub = !strcmp(a->dest_kind[i], "hub") ? "Just back it up - nothing else changes"
                        : !strcmp(a->dest_kind[i], "pc") ? "Goes straight into Cemu on your PC"
                        : "Shows up there as \"Sent to you\"";
        gfx_text(c, &font_small, x + 116, ry + 42, sub, C_MUTED);
        ry += row_h + 8;
    }
}

static void draw_history(Canvas *c, App *a) {
    dim(c);
    int w = 680, row_h = 58;
    int shown = a->hist_count < 7 ? a->hist_count : 7;
    int h = 40 + 56 + 16 + 40 + (shown ? shown * (row_h + 6) : 60) + 30;
    int x, y;
    card(c, w, h, &x, &y);
    Game *g = a->count ? &a->games[a->sel] : NULL;
    gfx_text(c, &font_title, x + 40, y + 40, "Version history", C_TEXT);
    if (g) gfx_text_fit(c, &font_body, x + 40, y + 96, w - 80, g->name, C_MUTED);
    int ry = y + 148;
    if (!a->hist_count) {
        gfx_text(c, &font_body, x + 40, ry + 10, "No versions on the hub yet.", C_MUTED);
        return;
    }
    int start = a->hist_sel >= shown ? a->hist_sel - shown + 1 : 0;
    for (int k = 0; k < shown; k++) {
        int i = start + k;
        int sel = i == a->hist_sel;
        gfx_round_rect(c, x + 40, ry, w - 80, row_h, 14, sel ? C_SURFACE2 : C_BG, 255);
        if (sel) gfx_round_rect_outline(c, x + 40, ry, w - 80, row_h, 14, 3, C_ACCENT, 255);
        char v[16], when[40], line[120];
        snprintf(v, sizeof(v), "v%d", a->hist_id[i]);
        gfx_text(c, &font_bold, x + 62, ry + (row_h - font_bold.line_h) / 2, v, C_TEXT);
        ui_format_ago(a->now, a->hist_time[i], when, sizeof(when));
        if (a->hist_label[i][0]) {
            // named saves ("before final boss") stand out
            gfx_text_fit(c, &font_body, x + 140, ry + 4, w - 330, a->hist_label[i], C_AMBER);
            snprintf(line, sizeof(line), "%s from %s", when, a->hist_dev[i]);
            gfx_text_fit(c, &font_small, x + 140, ry + 32, w - 330, line, C_MUTED);
        } else {
            snprintf(line, sizeof(line), "%s from %s", when, a->hist_dev[i]);
            gfx_text_fit(c, &font_body, x + 140, ry + (row_h - font_body.line_h) / 2, w - 330, line, C_MUTED);
        }
        if (i == 0) chip(c, x + w - 56, ry + (row_h - 32) / 2, "latest", C_GREEN, 1);
        else if (sel) gfx_text_right(c, &font_small, x + w - 60, ry + (row_h - font_small.line_h) / 2, "A  Restore", C_ACCENT);
        ry += row_h + 6;
    }
}

static void draw_toast(Canvas *c, App *a) {
    if (!a->toast_start || !a->toast[0]) return;
    float ms = since(a, a->toast_start);
    if (ms >= TOAST_MS) return;
    float in = ease_out(ms / 220.0f), out = clamp01((TOAST_MS - ms) / 300.0f);
    int alpha = (int)(255 * in * out);
    int lift = (int)(18 * (1 - in));   // slides up into place
    int tw = gfx_text_width(&font_body, a->toast);
    int w = tw + 76, h = 52, x = (UI_W - w) / 2, y = FOOTER_Y - h - 18 + lift;
    gfx_round_rect(c, x, y, w, h, 26, C_SURFACE2, alpha);
    gfx_round_rect_outline(c, x, y, w, h, 26, 2, C_BORDER, alpha);
    uint32_t col = a->toast_ok ? C_GREEN : C_RED;
    gfx_circle(c, x + 28, y + h / 2, 7, col, alpha);
    gfx_text(c, &font_body, x + 48, y + (h - font_body.line_h) / 2, a->toast, C_TEXT);
}

void ui_prepare(App *a) {
    gfx_init();
    if (!M.init) motion_update(a);
    if (a->view != M.view) { M.view = a->view; M.view_ms = a->ms; }
    g_open = ease_out(since(a, M.view_ms) / 220.0f);
    fx_prepare(a);
    picture_prepare();
    if (!a->count) return;
    if (a->sel < a->scroll) a->scroll = a->sel;
    if (a->sel >= a->scroll + VISIBLE_ROWS) a->scroll = a->sel - VISIBLE_ROWS + 1;
    int list = a->view != VIEW_SETTINGS && a->view != VIEW_REPORT && a->view != VIEW_HUB &&
               a->view != VIEW_WHATSNEW && a->view != VIEW_THEMES;
    if (!list) return;
    motion_update(a);
    // Shrink this frame's icons now, once, so the cores drawing bands of it just copy them.
    const int step = ROW_H + ROW_GAP;
    int first = (int)floorf(M.scroll) - 1, last = (int)floorf(M.scroll) + VISIBLE_ROWS + 1;
    if (first < 0) first = 0;
    if (last > a->count - 1) last = a->count - 1;
    for (int i = first; i <= last; i++) {
        int y = LIST_Y + (int)lroundf((i - M.scroll) * step);
        if (y + ROW_H < LIST_Y - step || y > LIST_BOTTOM + step) continue;
        const Game *g = &a->games[i];
        float near = 1.0f - fminf(1.0f, fabsf(i - M.sel));
        int ts = 56 + (int)(6 * near);
        if (g->icon) tile_pixels(g, ts, 14);
    }
    const Game *g = &a->games[a->sel];
    if (g->icon) {
        tile_pixels(g, 88, 22);
        if (g_glow_key != g->icon || g_glow_w != PANEL_W || g_glow_h != 210) {
            glow_render(g, PANEL_W, 210, 20);
            g_glow_key = g->icon; g_glow_w = PANEL_W; g_glow_h = 210;
        }
    }
}

void ui_draw(Canvas *c, App *a) {
    ui_prepare(a);
    ui_render(c, a);
}

void ui_render(Canvas *c, App *a) {
    int list = a->view != VIEW_SETTINGS && a->view != VIEW_REPORT && a->view != VIEW_HUB &&
               a->view != VIEW_WHATSNEW && a->view != VIEW_THEMES;
    backdrop_rows(c, 0, UI_H, list);
    fx_draw(c);
    if (a->view == VIEW_SETTINGS || a->view == VIEW_REPORT) {
        draw_header(c, a);
        draw_settings_menu(c, a);
    } else if (a->view == VIEW_HUB) {
        draw_header(c, a);
        draw_settings(c, a);
    } else if (a->view == VIEW_WHATSNEW) {
        draw_header(c, a);
        draw_whatsnew(c, a);
    } else if (a->view == VIEW_THEMES) {
        draw_header(c, a);
        draw_themes(c, a);
    } else {
        // Rows sliding in or out while scrolling are cut off at the list's edges.
        Canvas lc = *c;
        if (lc.top < LIST_Y - 10) lc.top = LIST_Y - 10;
        if (lc.h > LIST_BOTTOM + 10) lc.h = LIST_BOTTOM + 10;
        if (lc.top < lc.h) draw_list(&lc, a);
        draw_header(c, a);
        draw_panel(c, a);
    }
    if (a->view == VIEW_CONFIRM) draw_confirm(c, a);
    if (a->view == VIEW_BUSY) draw_busy(c, a);
    if (a->view == VIEW_MESSAGE) draw_message(c, a);
    if (a->view == VIEW_SENDTO) draw_sendto(c, a);
    if (a->view == VIEW_HISTORY) draw_history(c, a);
    if (a->view == VIEW_REPORT) draw_report(c, a);
    draw_footer(c, a);
    if (a->view == VIEW_LIST || a->view == VIEW_SETTINGS || a->view == VIEW_HUB || a->view == VIEW_THEMES) draw_toast(c, a);
    if (a->perf) {
        // milliseconds per part of the last frame (60 fps needs the total under 16.7)
        char line[96];
        float fps = a->perf_total > 0.5f ? 1000.0f / a->perf_total : 999;
        snprintf(line, sizeof(line), "%.1f ms  (%.0f fps)   %d cores: prep %.1f  draw %.1f  screens %.1f",
                 a->perf_total, fps > 999 ? 999 : fps, a->perf_cores, a->perf_prep, a->perf_draw, a->perf_out);
        int w = gfx_text_width(&font_small, line) + 24, py = FOOTER_Y - 48;
        gfx_round_rect(c, UI_W - w - 20, py, w, 34, 10, 0x000000, 210);
        gfx_text(c, &font_small, UI_W - w - 8, py + (34 - font_small.line_h) / 2, line, a->perf_total < 17 ? C_GREEN : 0xFBBF24);
    }
}
