// Save-folder logic, kept separate from Wii U APIs so it can be tested on a PC.
#pragma once
#include <stddef.h>
#include <time.h>
#include "tar.h"

#define MAX_GAMES 512

typedef struct {
    char   title_id[17];    // "0005000010143500"
    char   hub_id[17];      // the id the hub uses; differs when the hub's save came from another region's copy
    char   name[64];        // from meta.xml, e.g. "The Legend of Zelda: The Wind Waker HD"
    char   path[256];       // save root, e.g. "storage_mlc01:/usr/save/00050000/10143500"
    char   storage[8];      // "NAND" or "USB"
    // filled from the hub list
    int    hub_version;     // 0 = not on hub
    long   hub_time;
    long   hub_size;
    char   hub_device[41];
    char   hub_hash[41];
    int    hub_for_me;      // someone pressed "Send to" this console
    char   base_hash[41];   // fingerprint of the version this console last synced ("" if never)
    char   local_hash[41];  // fingerprint of what's on this console now
    long   local_time;      // newest file time in user/ (0 if unknown)
    int    local_empty;     // the game made a save folder but there's nothing in user/ yet
    int    icon_loaded;
    unsigned int *icon;     // 64x64 0x00RRGGBB, NULL if none (filled by the app)
    unsigned int *icon_hi;  // the same icon at full 128x128, for sharp tiles (may be NULL)
} Game;

// Scan "<root>/<8-hex>/" folders (root is e.g. "storage_mlc01:/usr/save/00050000").
// Appends to games[*count]. `storage` is a label shown in the UI.
int saves_scan(const char *root, const char *storage, Game *games, int *count, int max);

void saves_sort(Game *games, int count);

// Parse the hub's "/api/list/wiiu" text reply into the games array.
void saves_apply_hub_list(Game *games, int count, const char *text);

// Pack a save (whole save folder: user/ + meta/) into a tar.
int saves_pack(const Game *g, Buffer *out);

// Restore a downloaded tar into a save folder. Only "user/..." is written.
// If the archive's account folder (e.g. user/80000002) does not exist here,
// it is written into this console's account folder instead (see notes in saves.c).
// `target_account` gets the account folder that was written to (or "" if none).
// Returns files written or -1.
int saves_restore(const Game *g, const uint8_t *tar, size_t len, char *target_account, size_t tasz);

// Work out (without writing anything) which account folder a restore would use.
// Returns 0 on success; fills src_account/dst_account (may be "" if save has none).
int saves_plan_restore(const Game *g, const uint8_t *tar, size_t len,
                       char *src_account, char *dst_account, size_t sz);

// Back up a save into "<backup_dir>/<title_id>/<timestamp>.tar". Returns 0 on success.
int saves_backup(const Game *g, const char *backup_dir, char *out_path, size_t outsz);

// Fingerprint of a save's contents (see saves.c). out = 40 hex chars.
int saves_content_hash(const uint8_t *tar, size_t len, char out[41]);

// After saves_restore: read the written files back. Returns how many don't match (0 = all good).
int saves_verify(const Game *g, const uint8_t *tar, size_t len);

// The id to use when talking to the hub about this game.
const char *saves_hub_id(const Game *g);

// Remember fingerprints between runs (call once with a file path; save after scanning).
void saves_cache_open(const char *file);
void saves_cache_save(void);

// Pack + hash + newest mtime for one game (fills local_hash/local_time).
void saves_refresh_local(Game *g);

// Fill a Game for one save folder (used by the auto-backup plugin). Returns 0 if it exists.
int saves_load_one(const char *save_root, const char *title_id, const char *storage, Game *g);
