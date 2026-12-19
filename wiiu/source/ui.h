// SaveRelay UI - draws every screen into a 1280x720 canvas. No console APIs in here.
#pragma once
#include "gfx.h"
#include "saves.h"

#define UI_W 1280
#define UI_H 720

typedef enum { VIEW_LIST, VIEW_CONFIRM, VIEW_BUSY, VIEW_MESSAGE, VIEW_SETTINGS, VIEW_SENDTO, VIEW_HISTORY, VIEW_REPORT, VIEW_WHATSNEW, VIEW_THEMES, VIEW_HUB } View;

// A theme: colours, background pattern and corner style (see hub/saverelay_hub.py, themes).
enum { PAT_NONE, PAT_DOTS, PAT_GRID, PAT_SCANLINES, PAT_STARS, PAT_DIAGONAL };
// Animated backgrounds (the same as the hub page's srFx and the Thor's ThemeEffect).
enum { FX_NONE, FX_STARS, FX_SNOW, FX_BUBBLES, FX_FIREFLIES, FX_RAIN, FX_AURORA, FX_CODE,
       FX_FIREWORKS, FX_HEARTS, FX_LEAVES, FX_EMBERS, FX_CLOVERS, FX_SPOOKY, FX_FESTIVE,
       FX_HARVEST, FX_COUNT };
extern const char *const UI_EFFECTS[FX_COUNT];
typedef struct {
    uint32_t bg, surface, surface2, border, text, muted, faint, accent, accent2;
    int      pattern;
    int      radius_pct;          // 35 sharp, 100 normal, 150 round
    int      effect;              // FX_*
    char     name[28];
    char     author[24];
} UiTheme;
extern UiTheme g_theme;
void ui_theme_default(UiTheme *t);
// A line from the hub's /api/themes: T src name author 9 colours pattern corners. 0 on success.
int  ui_theme_parse(UiTheme *t, const char *line);
// Make a theme the one everything is drawn with.
void ui_theme_use(const UiTheme *t);

// Your own background picture (set on the hub's Themes page): 1280x720 RGB, tinted toward the
// theme's background colour by dim percent (0..85). NULL takes it away. The pixels are copied.
void ui_set_picture(const uint8_t *rgb, int dim);
int  ui_has_picture(void);

typedef enum { HUB_CHECKING, HUB_ONLINE, HUB_OFFLINE, HUB_NOT_SET } HubState;

typedef enum { ACT_NONE, ACT_UPLOAD, ACT_DOWNLOAD, ACT_BACKUP_ALL, ACT_FORCE_UPLOAD, ACT_UPDATE } Action;

typedef struct {
    Game    *games;
    int      count;
    int      sel;
    int      scroll;
    long     now;            // unix time, for "3 h ago"
    unsigned frame;          // frames drawn
    unsigned ms;             // clock in milliseconds; every animation is timed by this

    HubState hub_state;
    char     hub_addr[64];   // "192.168.1.20:8642"

    View     view;

    // confirm dialog
    Action   pending;
    char     dlg_title[80];
    char     dlg_body[600];
    char     dlg_ok[40];

    // busy
    char     busy_text[120];
    int      busy_progress;  // 0..100, -1 = unknown

    // message
    int      msg_ok;
    unsigned msg_start;      // ms when the message appeared (its icon animates in)
    char     msg_title[80];
    char     msg_body[600];

    // settings
    char     edit_digits[17];  // 12 IP digits + 4 port digits, e.g. "1921680010208642"
    int      edit_cursor;      // 0..15

    // "Send to" picker (index 0 = keep on hub only)
    int      dest_count;
    int      dest_sel;
    char     dest_id[8][41];
    char     dest_label[8][48];
    char     dest_kind[8][8];     // "hub", "device", "pc"

    // version history of the selected game (newest first)
    int      hist_count;
    int      hist_sel;
    int      hist_id[12];
    long     hist_time[12];
    char     hist_dev[12][41];
    char     hist_label[12][61];
    int      pending_version;     // 0 = latest

    // what's new (from the hub): versions, and rows of changes for each
#define WN_VERSIONS 8
#define WN_ROWS     96
    int      wn_count;              // versions loaded; 0 = couldn't load
    int      wn_sel;                // selected version
    int      wn_scroll;             // first row shown (counted from the version's first row)
    char     wn_ver[WN_VERSIONS][32];
    char     wn_title[WN_VERSIONS][64];
    int      wn_first[WN_VERSIONS + 1];   // rows of version i: wn_first[i] .. wn_first[i+1]-1
    char     wn_kind[WN_ROWS];      // 'G' group heading, 'I' change
    char     wn_cat[WN_ROWS];       // 'N' new, 'I' improved, 'F' fixed, 'O' other
    char     wn_text[WN_ROWS][72];
    char     wn_detail[WN_ROWS][260];

    // themes to pick from (from the hub)
#define TH_MAX 64
    int      th_count;
    int      th_sel;
    int      th_scroll;           // first row of cards shown
    UiTheme  th[TH_MAX];

    // Settings: the row picked (see SET_* in ui.c)
    int      set_sel;

    // performance numbers (Settings, Performance numbers): how long the last frame took.
    // draw and out are added up over all cores (drawing, and copying to the two screens).
    int      perf, perf_cores;
    float    perf_prep, perf_draw, perf_out, perf_total;

    // toast
    char     toast[120];
    int      toast_ok;
    unsigned toast_start;    // ms when the toast appeared; 0 = none

    const char *version;
    const char *device_label;  // "Wii U"
} App;

// colours: the theme's (they change when you pick a theme), plus fixed ones for good/warning/bad
#define C_BG       (g_theme.bg)
#define C_SURFACE  (g_theme.surface)
#define C_SURFACE2 (g_theme.surface2)
#define C_BORDER   (g_theme.border)
#define C_TEXT     (g_theme.text)
#define C_MUTED    (g_theme.muted)
#define C_FAINT    (g_theme.faint)
#define C_ACCENT   (g_theme.accent)
#define C_ACCENT2  (g_theme.accent2)
#define C_GREEN    0x34D399
#define C_AMBER    0xFBBF24
#define C_RED      0xF87171

typedef enum { ST_LOCAL_ONLY, ST_IN_SYNC, ST_HUB_NEWER, ST_LOCAL_NEWER, ST_SENT_TO_YOU, ST_CONFLICT } SyncState;
SyncState ui_sync_state(const Game *g);

// What pressing A ("Sync") does for a game.
typedef enum { SMART_NONE, SMART_DOWNLOAD, SMART_UPLOAD, SMART_CHOOSE } SmartAction;
SmartAction ui_smart_action(const Game *g);

// Call when game icons are freed or reloaded (drops cached artwork).
void ui_forget_icons(void);

void ui_draw(Canvas *c, App *a);           // = ui_prepare, then ui_render
// Drawing in parts, so several CPU cores can each draw a band of rows at the same time:
// ui_prepare once per frame (moves animations along, readies cached artwork), then
// ui_render for each band (a Canvas whose top..h is that band). ui_render changes nothing.
void ui_prepare(App *a);
void ui_render(Canvas *c, App *a);
// Optional: called around the rare cache fills that can happen while bands are being drawn.
extern void (*ui_lock)(void), (*ui_unlock)(void);
// True while something on screen is moving, so the app should keep redrawing.
int  ui_animating(const App *a);
void ui_format_ago(long now, long t, char *out, size_t sz);
// How many rows of the selected version fit from wn_scroll on (for scrolling limits).
int  ui_whatsnew_fit(const App *a, int from);
// The Settings menu, top to bottom.
enum { SET_HUB, SET_FIND, SET_THEME, SET_WHATSNEW, SET_REPORT, SET_PERF, SET_ABOUT, SET_COUNT };
// Read the hub's /api/whats-new text into the app. Returns the number of versions.
int  ui_whatsnew_parse(App *a, const char *text);
