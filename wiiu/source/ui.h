// SaveRelay UI - draws every screen into a 1280x720 canvas. No console APIs in here.
#pragma once
#include "gfx.h"
#include "saves.h"

#define UI_W 1280
#define UI_H 720

typedef enum { VIEW_LIST, VIEW_CONFIRM, VIEW_BUSY, VIEW_MESSAGE, VIEW_SETTINGS, VIEW_SENDTO, VIEW_HISTORY, VIEW_REPORT, VIEW_WHATSNEW } View;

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

    // toast
    char     toast[120];
    int      toast_ok;
    unsigned toast_start;    // ms when the toast appeared; 0 = none

    const char *version;
    const char *device_label;  // "Wii U"
} App;

// colours (exported so the app can reuse them)
#define C_BG       0x07080A
#define C_SURFACE  0x101216
#define C_SURFACE2 0x181B21
#define C_BORDER   0x22262E
#define C_TEXT     0xF2F4F8
#define C_MUTED    0x8A919E
#define C_FAINT    0x525865
#define C_ACCENT   0x5B8CFF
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

void ui_draw(Canvas *c, App *a);
// True while something on screen is moving, so the app should keep redrawing.
int  ui_animating(const App *a);
void ui_format_ago(long now, long t, char *out, size_t sz);
// How many rows of the selected version fit from wn_scroll on (for scrolling limits).
int  ui_whatsnew_fit(const App *a, int from);
// Read the hub's /api/whats-new text into the app. Returns the number of versions.
int  ui_whatsnew_parse(App *a, const char *text);
