// SaveRelay for PS Vita: finding saves on the Vita, packing them for the hub and putting
// them back. Two kinds:
//   psp   PSP games in Adrenaline:  ux0:pspemu/PSP/SAVEDATA/<folder>  (same files PPSSPP uses)
//   vita  Vita games, unencrypted by the reSavedata or SavedataPlus plugin (same files Vita3K uses)
#pragma once
#include <stddef.h>
#include <stdint.h>
#include "tar.h"

#define MAX_GAMES   200
#define MAX_FOLDERS 12

typedef enum {
    ST_LOCAL,     // only on this Vita
    ST_SYNCED,    // the hub has exactly this save
    ST_UPLOAD,    // changed here since the last sync
    ST_DOWNLOAD,  // newer on the hub
    ST_BOTH,      // changed here and on another device
    ST_DIFFERENT, // never synced from here, and the hub's copy is different
    ST_SENT,      // someone sent the hub's copy to this Vita
    ST_AWAY,      // only on the hub
} SyncState;

typedef struct {
    char platform[8];           // "psp" or "vita"
    char id[40];                // ULUS10041, PCSE00120
    char name[128];
    // where it lives on this Vita
    char root[200];             // psp: the SAVEDATA folder;  vita: the game's save folder
    char folders[MAX_FOLDERS][48];   // psp: the save folders (ULUS10041DATA00...)
    int  nfolders;
    int  has_local;
    long local_time;            // newest file, unix seconds
    char local_hash[41];
    char icon_path[220];        // a PNG, or ""
    // on the hub
    int  on_hub;
    char hub_name[128];
    int  hub_version;
    long hub_time;
    char hub_device[64];
    char hub_hash[41];
    int  sent_to_me;
    char base_hash[41];         // what this Vita last synced
    SyncState state;
    void *icon;                 // vita2d_texture*, loaded by the UI
    int  icon_tried;
} Game;

// The Vita save plugin that's set up, if any ("reSavedata", "SavedataPlus" or "").
const char *vsaves_vita_mode(void);

// Find every save on this Vita. Returns how many.
int vsaves_scan(Game *games, int max);

// Merge the hub's list for one platform (text from /api/list). Adds games only on the hub.
void vsaves_apply_hub(Game *games, int *count, int max, const char *platform, const char *text);

// Work out each game's SyncState.
void vsaves_states(Game *games, int count);

// The save as a tar for the hub. Returns files packed, or -1.
int vsaves_pack(const Game *g, Buffer *out);

// Put a save from the hub on this Vita (the current one is backed up first).
// Returns files written, or -1 with a message in err.
int vsaves_restore(Game *g, const uint8_t *tar, size_t len, char *err, size_t errsz);

// Back the current save up to ux0:data/SaveRelay/backups. Returns 0 if done (or nothing to back up).
int vsaves_backup(const Game *g);

// Same fingerprint the hub and the other apps use.
int vsaves_hash(const uint8_t *tar, size_t len, char out[41]);

// A text value from a PARAM.SFO file ("TITLE"), or 0.
int sfo_string(const char *path, const char *key, char *out, size_t outsz);

void vsaves_log(const char *fmt, ...);

#define SR_DIR "ux0:data/SaveRelay"
