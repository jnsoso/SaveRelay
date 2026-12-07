// Minimal ustar (tar) writer/reader. Portable C: works on Wii U (wut/newlib) and PC.
#pragma once
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint8_t *data;
    size_t   len;
    size_t   cap;
} Buffer;

void buf_free(Buffer *b);

// Pack every file under `root` (recursively) into `out` as a tar.
// Paths inside the tar are relative to root, e.g. "user/80000001/save.dat".
// Returns number of files packed, or -1 on error (message in tar_error()).
int tar_pack_dir(const char *root, Buffer *out);

// Optional hook to change/skip paths when unpacking.
// Write the new relative path into `out` (size outsz) and return 1, or return 0 to skip.
typedef int (*tar_path_filter)(const char *in, char *out, size_t outsz, void *ctx);

// Unpack a tar held in memory into `root`. Existing files are overwritten in place.
// Returns number of files written, or -1 on error.
int tar_unpack_to_dir(const uint8_t *data, size_t len, const char *root,
                      tar_path_filter filter, void *ctx);

// List the top-level path entries of a tar (calls cb for every regular file).
typedef void (*tar_list_cb)(const char *path, size_t size, void *ctx);
int tar_list(const uint8_t *data, size_t len, tar_list_cb cb, void *ctx);

// Visit every entry (type '0' file, '5' dir). Return non-zero from cb to stop.
typedef int (*tar_entry_cb)(const char *path, char type, const uint8_t *data, size_t size, void *ctx);
int tar_foreach(const uint8_t *data, size_t len, tar_entry_cb cb, void *ctx);

const char *tar_error(void);

// Helpers shared with the app
int mkdirs(const char *path);   // mkdir -p
