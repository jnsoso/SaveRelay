// Public-domain style compact SHA-1 (used only to tell whether two saves are identical).
#include "sha1.h"
#include <string.h>

#define ROL(v, b) (((v) << (b)) | ((v) >> (32 - (b))))

static void transform(uint32_t st[5], const uint8_t blk[64]) {
    uint32_t w[80];
    for (int i = 0; i < 16; i++)
        w[i] = (uint32_t)blk[i * 4] << 24 | (uint32_t)blk[i * 4 + 1] << 16 | (uint32_t)blk[i * 4 + 2] << 8 | blk[i * 4 + 3];
    for (int i = 16; i < 80; i++) w[i] = ROL(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    uint32_t a = st[0], b = st[1], c = st[2], d = st[3], e = st[4];
    for (int i = 0; i < 80; i++) {
        uint32_t f, k;
        if (i < 20)      { f = (b & c) | (~b & d);           k = 0x5A827999; }
        else if (i < 40) { f = b ^ c ^ d;                    k = 0x6ED9EBA1; }
        else if (i < 60) { f = (b & c) | (b & d) | (c & d);  k = 0x8F1BBCDC; }
        else             { f = b ^ c ^ d;                    k = 0xCA62C1D6; }
        uint32_t t = ROL(a, 5) + f + e + k + w[i];
        e = d; d = c; c = ROL(b, 30); b = a; a = t;
    }
    st[0] += a; st[1] += b; st[2] += c; st[3] += d; st[4] += e;
}

void sha1_init(Sha1 *s) {
    s->st[0] = 0x67452301; s->st[1] = 0xEFCDAB89; s->st[2] = 0x98BADCFE;
    s->st[3] = 0x10325476; s->st[4] = 0xC3D2E1F0;
    s->count = 0;
}

void sha1_update(Sha1 *s, const void *data, size_t len) {
    const uint8_t *p = data;
    size_t fill = (size_t)(s->count & 63);
    s->count += len;
    if (fill) {
        size_t take = 64 - fill < len ? 64 - fill : len;
        memcpy(s->buf + fill, p, take);
        p += take; len -= take; fill += take;
        if (fill < 64) return;
        transform(s->st, s->buf);
    }
    while (len >= 64) { transform(s->st, p); p += 64; len -= 64; }
    memcpy(s->buf, p, len);
}

void sha1_final(Sha1 *s, char hex[41]) {
    uint64_t bits = s->count * 8;
    uint8_t pad = 0x80, zero = 0, lenb[8];
    sha1_update(s, &pad, 1);
    while ((s->count & 63) != 56) sha1_update(s, &zero, 1);
    for (int i = 0; i < 8; i++) lenb[i] = (uint8_t)(bits >> (56 - 8 * i));
    sha1_update(s, lenb, 8);
    static const char *h = "0123456789abcdef";
    for (int i = 0; i < 5; i++)
        for (int j = 0; j < 4; j++) {
            uint8_t b = (uint8_t)(s->st[i] >> (24 - 8 * j));
            hex[(i * 4 + j) * 2] = h[b >> 4];
            hex[(i * 4 + j) * 2 + 1] = h[b & 15];
        }
    hex[40] = 0;
}
