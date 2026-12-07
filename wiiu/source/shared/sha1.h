#pragma once
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint32_t st[5];
    uint64_t count;
    uint8_t  buf[64];
} Sha1;

void sha1_init(Sha1 *s);
void sha1_update(Sha1 *s, const void *data, size_t len);
void sha1_final(Sha1 *s, char hex[41]);
