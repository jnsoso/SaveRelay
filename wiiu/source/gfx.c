#include "gfx.h"

#include <math.h>
#include <string.h>

// Pixels are stored as 0xRRGGBBAA (alpha always 0xFF), the format of the Wii U's screen
// buffers, so the TV picture can be drawn straight into the screen. Colours passed in are
// still 0xRRGGBB.

// Mix src (0xRRGGBB) over dst (a pixel). No divisions (they're slow on the Wii U's CPU): red
// and blue are mixed together in one multiply, green in another, with the weight 0..256.
static inline uint32_t blend(uint32_t dst, uint32_t src, int a) {
    if (a <= 0) return dst;
    if (a >= 255) return GFX_PX(src);
    uint32_t w = (uint32_t)a + ((uint32_t)a >> 7), iw = 256 - w;
    uint32_t d = dst >> 8;
    uint32_t rb = (((src & 0xFF00FF) * w + (d & 0xFF00FF) * iw) >> 8) & 0xFF00FF;
    uint32_t g = (((src & 0x00FF00) * w + (d & 0x00FF00) * iw) >> 8) & 0x00FF00;
    return ((rb | g) << 8) | 0xFF;
}

// Fill row[x0..x1) with color at alpha: straight stores when opaque, otherwise the
// colour's share is worked out once for the whole run.
static inline void span(uint32_t *row, int x0, int x1, uint32_t color, int a) {
    if (a <= 0 || x1 <= x0) return;
    if (a >= 255) { uint32_t p = GFX_PX(color); for (int i = x0; i < x1; i++) row[i] = p; return; }
    uint32_t w = (uint32_t)a + ((uint32_t)a >> 7), iw = 256 - w;
    uint32_t crb = (color & 0xFF00FF) * w, cg = (color & 0x00FF00) * w;
    for (int i = x0; i < x1; i++) {
        uint32_t d = row[i] >> 8;
        row[i] = (((((crb + (d & 0xFF00FF) * iw) >> 8) & 0xFF00FF) | (((cg + (d & 0x00FF00) * iw) >> 8) & 0x00FF00)) << 8) | 0xFF;
    }
}

void gfx_mask(Canvas *c, const uint8_t *mask, int mw, int mh, float x, float y, float w, float h, uint32_t color, int alpha) {
    if (w < 1 || h < 1 || alpha <= 0) return;
    int x0 = (int)x, y0 = (int)y, x1 = (int)(x + w) + 1, y1 = (int)(y + h) + 1;
    if (x0 < 0) x0 = 0;
    if (y0 < c->top) y0 = c->top;
    if (x1 > c->w) x1 = c->w;
    if (y1 > c->h) y1 = c->h;
    float sx = mw / w, sy = mh / h;
    for (int j = y0; j < y1; j++) {
        int my = (int)((j + .5f - y) * sy);
        if (my < 0 || my >= mh) continue;
        const uint8_t *mr = mask + my * mw;
        uint32_t *row = &c->px[j * c->w];
        for (int i = x0; i < x1; i++) {
            int mx = (int)((i + .5f - x) * sx);
            if (mx < 0 || mx >= mw || !mr[mx]) continue;
            row[i] = blend(row[i], color, mr[mx] * alpha / 255);
        }
    }
}

static inline void plot(Canvas *c, int x, int y, uint32_t color, int a) {
    if ((unsigned)x >= (unsigned)c->w || y < c->top || y >= c->h) return;
    uint32_t *p = &c->px[y * c->w + x];
    *p = blend(*p, color, a);
}

void gfx_fresh_row(uint32_t *row, int n) {
#if defined(__PPC__) || defined(__powerpc__)
    // dcbz: claim each whole 32-byte cache line without reading it from memory first
    uintptr_t a = ((uintptr_t)row + 31) & ~(uintptr_t)31, end = ((uintptr_t)(row + n)) & ~(uintptr_t)31;
    for (; a < end; a += 32) __asm__ volatile("dcbz 0,%0" : : "r"(a) : "memory");
#else
    (void)row; (void)n;
#endif
}

void gfx_clear(Canvas *c, uint32_t color) {
    uint32_t p = GFX_PX(color);
    for (int i = c->top * c->w; i < c->w * c->h; i++) c->px[i] = p;
}

void gfx_rect(Canvas *c, int x, int y, int w, int h, uint32_t color, int alpha) {
    int x0 = x < 0 ? 0 : x, y0 = y < c->top ? c->top : y;
    int x1 = x + w > c->w ? c->w : x + w, y1 = y + h > c->h ? c->h : y + h;
    for (int j = y0; j < y1; j++) span(&c->px[j * c->w], x0, x1, color, alpha);
}

// Square root for edge smoothing. The Wii U's CPU has no square-root instruction (sqrtf is a
// slow library call there), but it does have a quick reciprocal estimate; two refinement steps
// make it exact to far better than a 256th of a pixel.
static inline float fsqrt(float x) {
    if (x <= 0) return 0;
    union { float f; uint32_t i; } u = { x };
    u.i = 0x5F3759DF - (u.i >> 1);
    float y = u.f;
    y = y * (1.5f - 0.5f * x * y * y);
    y = y * (1.5f - 0.5f * x * y * y);
    return x * y;
}
static inline float fmin2(float a, float b) { return a < b ? a : b; }

// coverage of a pixel by a rounded rect, using distance to the corner circle
static float rr_cover(float px, float py, float x, float y, float w, float h, float r) {
    float cx = px < x + r ? x + r : (px > x + w - r ? x + w - r : px);
    float cy = py < y + r ? y + r : (py > y + h - r ? y + h - r : py);
    float dx = px - cx, dy = py - cy;
    float d = fsqrt(dx * dx + dy * dy) - r;
    // also handle edges
    float ex = fmin2(px - x, x + w - px), ey = fmin2(py - y, y + h - py);
    float edge = fmin2(ex, ey);
    float cov = 0.5f - d;
    if (cov > 1) cov = 1;
    if (edge + 0.5f < cov) cov = edge + 0.5f;
    return cov < 0 ? 0 : (cov > 1 ? 1 : cov);
}

int gfx_radius_pct = 100;

// How much of each pixel in a rounded corner is covered (0..255), worked out once per radius
// at start-up (gfx_init) instead of a square root per pixel per frame. Laid out for the
// top-left corner; the other three are mirror images.
#define MASK_MAX_R 64
static uint8_t *g_corner[MASK_MAX_R + 1];
static uint8_t g_corner_bits[(MASK_MAX_R + 1) * (MASK_MAX_R + 1) * (2 * MASK_MAX_R + 1) / 6 + MASK_MAX_R + 1];

void gfx_init(void) {
    if (g_corner[1]) return;
    uint8_t *p = g_corner_bits;
    for (int r = 1; r <= MASK_MAX_R; r++) {
        g_corner[r] = p;
        for (int v = 0; v < r; v++)
            for (int u = 0; u < r; u++) {
                float cov = rr_cover(u + 0.5f, v + 0.5f, 0, 0, 4.0f * r, 4.0f * r, (float)r);
                *p++ = (uint8_t)(cov * 255 + 0.5f);
            }
    }
}

// span, minus the box [hx0,hx1) x [hy0,hy1) if this row passes through it
static inline void span_h(uint32_t *row, int j, int x0, int x1, uint32_t color, int a,
                          int hx0, int hy0, int hx1, int hy1) {
    if (j < hy0 || j >= hy1 || hx1 <= x0 || hx0 >= x1) { span(row, x0, x1, color, a); return; }
    span(row, x0, hx0, color, a);
    span(row, hx1, x1, color, a);
}

static inline int mask_alpha(int alpha, int m) { return (alpha * m * 257 + 32768) >> 16; }

static void round_rect(Canvas *c, int x, int y, int w, int h, int r, uint32_t color, int alpha,
                       int hx0, int hy0, int hx1, int hy1, const uint32_t *row_rgb) {
    if (gfx_radius_pct != 100) r = r * gfx_radius_pct / 100;
    if (r * 2 > w) r = w / 2;
    if (r * 2 > h) r = h / 2;
    if (w <= 0 || h <= 0 || alpha <= 0) return;
    const uint8_t *mask = r > 0 && r <= MASK_MAX_R ? g_corner[r] : NULL;
    int cx0 = x < 0 ? 0 : x, cx1 = x + w > c->w ? c->w : x + w;
    int j0 = y < c->top ? c->top : y, j1 = y + h > c->h ? c->h : y + h;
    for (int j = j0; j < j1; j++) {
        uint32_t *row = &c->px[j * c->w];
        if (row_rgb) color = row_rgb[j];
        if (j >= y + r && j < y + h - r) { span_h(row, j, cx0, cx1, color, alpha, hx0, hy0, hx1, hy1); continue; }
        // a corner row: the middle is solid, only the ends need antialiasing
        int m0 = x + r, m1 = x + w - r;
        span_h(row, j, m0 < cx0 ? cx0 : m0, m1 > cx1 ? cx1 : m1, color, alpha, hx0, hy0, hx1, hy1);
        if (mask) {
            int v = j < y + r ? j - y : (y + h - 1) - j;          // rows from the top (or bottom) edge
            const uint8_t *mr = mask + v * r;
            for (int u = 0; u < r; u++) {
                int a = mask_alpha(alpha, mr[u]);
                if (!a) continue;
                int il = x + u, ir = x + w - 1 - u;
                if (il >= cx0 && il < cx1) row[il] = blend(row[il], color, a);
                if (ir >= cx0 && ir < cx1 && ir != il) row[ir] = blend(row[ir], color, a);
            }
            continue;
        }
        for (int i = x; i < m0; i++) {
            if (i < cx0 || i >= cx1) continue;
            float cov = rr_cover(i + 0.5f, j + 0.5f, (float)x, (float)y, (float)w, (float)h, (float)r);
            if (cov > 0) row[i] = blend(row[i], color, (int)(alpha * cov));
        }
        for (int i = m1 < x ? x : m1; i < x + w; i++) {
            if (i < cx0 || i >= cx1) continue;
            float cov = rr_cover(i + 0.5f, j + 0.5f, (float)x, (float)y, (float)w, (float)h, (float)r);
            if (cov > 0) row[i] = blend(row[i], color, (int)(alpha * cov));
        }
    }
}

void gfx_round_rect(Canvas *c, int x, int y, int w, int h, int r, uint32_t color, int alpha) {
    round_rect(c, x, y, w, h, r, color, alpha, 0, 0, 0, 0, NULL);
}

void gfx_round_rect_rows(Canvas *c, int x, int y, int w, int h, int r, const uint32_t *row_rgb) {
    round_rect(c, x, y, w, h, r, 0, 255, 0, 0, 0, 0, row_rgb);
}

void gfx_round_rect_around(Canvas *c, int x, int y, int w, int h, int r, uint32_t color, int alpha,
                           int hx, int hy, int hw, int hh) {
    round_rect(c, x, y, w, h, r, color, alpha, hx, hy, hx + hw, hy + hh, NULL);
}

void gfx_round_rect_outline(Canvas *c, int x, int y, int w, int h, int r, int t, uint32_t color, int alpha) {
    if (gfx_radius_pct != 100) r = r * gfx_radius_pct / 100;
    if (r * 2 > w) r = w / 2;
    if (r * 2 > h) r = h / 2;
    if (w <= 0 || h <= 0 || t <= 0) return;
    // Only the four corners are curved: there the coverage is worked out per pixel. Elsewhere
    // the outline is straight bands t pixels thick, drawn as plain spans.
    int k = r > t ? r : t;                     // corner square size
    if (k * 2 > w) k = w / 2;
    if (k * 2 > h) k = h / 2;
    int ri = r > t ? r - t : 0;
    int cx0 = x < 0 ? 0 : x, cx1 = x + w > c->w ? c->w : x + w;
    for (int j = y < c->top ? c->top : y; j < y + h && j < c->h; j++) {
        uint32_t *row = &c->px[j * c->w];
        int corner_row = j < y + k || j >= y + h - k;
        int band = j < y + t || j >= y + h - t;            // in the top or bottom edge
        int m0 = corner_row ? x + k : x, m1 = corner_row ? x + w - k : x + w;
        if (band) {
            span(row, m0 < cx0 ? cx0 : m0, m1 > cx1 ? cx1 : m1, color, alpha);
        } else if (!corner_row) {
            int l1 = x + t, r0 = x + w - t;
            span(row, cx0, l1 > cx1 ? cx1 : l1, color, alpha);
            span(row, r0 < cx0 ? cx0 : r0, cx1, color, alpha);
        }
        if (!corner_row) continue;
        for (int side = 0; side < 2; side++) {
            int i0 = side ? x + w - k : x, i1 = side ? x + w : x + k;
            for (int i = i0; i < i1; i++) {
                if (i < cx0 || i >= cx1) continue;
                float o = rr_cover(i + 0.5f, j + 0.5f, x, y, w, h, r);
                float in = rr_cover(i + 0.5f, j + 0.5f, x + t, y + t, w - 2 * t, h - 2 * t, ri);
                float cov = o - in;
                if (cov > 0) row[i] = blend(row[i], color, (int)(alpha * cov));
            }
        }
    }
}

void gfx_circle(Canvas *c, float cx, float cy, float r, uint32_t color, int alpha) {
    int x0 = (int)floorf(cx - r - 1), x1 = (int)ceilf(cx + r + 1);
    int y0 = (int)floorf(cy - r - 1), y1 = (int)ceilf(cy + r + 1);
    if (y0 < c->top) y0 = c->top;
    if (y1 > c->h - 1) y1 = c->h - 1;
    for (int j = y0; j <= y1; j++)
        for (int i = x0; i <= x1; i++) {
            float dx = i + 0.5f - cx, dy = j + 0.5f - cy;
            float cov = r + 0.5f - fsqrt(dx * dx + dy * dy);
            if (cov <= 0) continue;
            if (cov > 1) cov = 1;
            plot(c, i, j, color, (int)(alpha * cov));
        }
}

void gfx_soft_dot(Canvas *c, float cx, float cy, float r, uint32_t color, int alpha) {
    if (r <= 0 || alpha <= 0) return;
    int x0 = (int)(cx - r), x1 = (int)(cx + r) + 1, y0 = (int)(cy - r), y1 = (int)(cy + r) + 1;
    if (x0 < 0) x0 = 0;
    if (x1 > c->w) x1 = c->w;
    if (y0 < c->top) y0 = c->top;
    if (y1 > c->h) y1 = c->h;
    float inv = 1.0f / (r * r);
    for (int j = y0; j < y1; j++) {
        uint32_t *row = &c->px[j * c->w];
        float dy = j + 0.5f - cy, dy2 = dy * dy;
        for (int i = x0; i < x1; i++) {
            float dx = i + 0.5f - cx, k = 1.0f - (dx * dx + dy2) * inv;
            if (k <= 0) continue;
            int a = (int)(alpha * k * k * k);
            if (a > 0) row[i] = blend(row[i], color, a);
        }
    }
}

void gfx_add_span(uint32_t *row, int x0, int x1, uint32_t color, int k) {
    if (k <= 0) return;
    uint32_t r = ((color >> 16) & 255) * k >> 8, g = ((color >> 8) & 255) * k >> 8, b = (color & 255) * k >> 8;
    for (int i = x0; i < x1; i++) {
        uint32_t p = row[i];
        uint32_t pr = (p >> 24) + r, pg = ((p >> 16) & 255) + g, pb = ((p >> 8) & 255) + b;
        row[i] = ((pr > 255 ? 255 : pr) << 24) | ((pg > 255 ? 255 : pg) << 16) | ((pb > 255 ? 255 : pb) << 8) | 0xFF;
    }
}

void gfx_line(Canvas *c, float x0, float y0, float x1, float y1, float th, uint32_t color, int alpha) {
    float minx = fminf(x0, x1) - th, maxx = fmaxf(x0, x1) + th;
    float miny = fminf(y0, y1) - th, maxy = fmaxf(y0, y1) + th;
    float dx = x1 - x0, dy = y1 - y0, len2 = dx * dx + dy * dy;
    float hw = th / 2;
    int jy0 = (int)miny < c->top ? c->top : (int)miny, jy1 = (int)maxy > c->h - 1 ? c->h - 1 : (int)maxy;
    for (int j = jy0; j <= jy1; j++)
        for (int i = (int)minx; i <= (int)maxx; i++) {
            float px = i + 0.5f, py = j + 0.5f;
            float t = len2 > 0 ? ((px - x0) * dx + (py - y0) * dy) / len2 : 0;
            if (t < 0) t = 0;
            if (t > 1) t = 1;
            float qx = x0 + t * dx - px, qy = y0 + t * dy - py;
            float cov = hw + 0.5f - fsqrt(qx * qx + qy * qy);
            if (cov <= 0) continue;
            if (cov > 1) cov = 1;
            plot(c, i, j, color, (int)(alpha * cov));
        }
}

void gfx_arc(Canvas *c, float cx, float cy, float r, float th, float a0, float sweep,
             float fade, uint32_t color, int alpha) {
    const float TAU = 6.2831853f;
    if (sweep <= 0) return;
    if (sweep > TAU) sweep = TAU;
    float hw = th / 2, ro = r + hw + 1;
    int x0 = (int)floorf(cx - ro), x1 = (int)ceilf(cx + ro);
    int y0 = (int)floorf(cy - ro), y1 = (int)ceilf(cy + ro);
    if (y0 < c->top) y0 = c->top;
    if (y1 > c->h - 1) y1 = c->h - 1;
    // round caps at both ends
    float ex = cx + r * cosf(a0 + sweep), ey = cy + r * sinf(a0 + sweep);
    for (int j = y0; j <= y1; j++)
        for (int i = x0; i <= x1; i++) {
            float dx = i + 0.5f - cx, dy = j + 0.5f - cy;
            float d = fsqrt(dx * dx + dy * dy);
            float cov = hw + 0.5f - fabsf(d - r);
            if (cov <= 0) continue;
            if (cov > 1) cov = 1;
            if (sweep >= TAU) { plot(c, i, j, color, (int)(alpha * cov)); continue; }   // full ring: no angle math
            float ang = atan2f(dy, dx) - a0;
            ang = fmodf(ang, TAU);
            if (ang < 0) ang += TAU;
            float k;
            if (ang <= sweep) {
                float pos = ang / sweep;   // 0 at the tail, 1 at the head
                k = (fade > 0 && pos < fade) ? pos / fade : 1.0f;
            } else {
                // only the head gets a round cap (the tail fades instead when fade > 0)
                float qx = i + 0.5f - ex, qy = j + 0.5f - ey;
                float cap = hw + 0.5f - fsqrt(qx * qx + qy * qy);
                if (cap <= 0) continue;
                cov = cap > 1 ? 1 : cap;
                k = 1.0f;
            }
            plot(c, i, j, color, (int)(alpha * cov * k));
        }
}

// ---------------------------------------------------------------- text

static const Glyph *glyph(const Font *f, char ch) {
    unsigned char u = (unsigned char)ch;
    if (u < 32 || u > 126) u = '?';
    return &f->glyphs[u - 32];
}

int gfx_text(Canvas *c, const Font *f, int x, int y, const char *s, uint32_t color) {
    for (; *s; s++) {
        const Glyph *g = glyph(f, *s);
        const uint8_t *b = f->bits + g->off;
        int gx = x + g->xoff, gy = y + g->yoff;
        // only the part of the letter inside the canvas (and this band of it)
        int j0 = gy < c->top ? c->top - gy : 0, j1 = gy + g->h > c->h ? c->h - gy : g->h;
        int i0 = gx < 0 ? -gx : 0, i1 = gx + g->w > c->w ? c->w - gx : g->w;
        for (int j = j0; j < j1; j++) {
            const uint8_t *br = b + j * g->w;
            uint32_t *row = &c->px[(gy + j) * c->w + gx];
            for (int i = i0; i < i1; i++) {
                int a = br[i];
                if (a) row[i] = blend(row[i], color, a);
            }
        }
        x += g->adv;
    }
    return x;
}

int gfx_text_width(const Font *f, const char *s) {
    int w = 0;
    for (; *s; s++) w += glyph(f, *s)->adv;
    return w;
}

void gfx_text_fit(Canvas *c, const Font *f, int x, int y, int max_w, const char *s, uint32_t color) {
    if (gfx_text_width(f, s) <= max_w) { gfx_text(c, f, x, y, s, color); return; }
    int dots = gfx_text_width(f, "...");
    char buf[256];
    int n = 0, w = 0;
    for (; s[n] && n < 250; n++) {
        int a = glyph(f, s[n])->adv;
        if (w + a + dots > max_w) break;
        w += a;
    }
    while (n > 0 && s[n - 1] == ' ') n--;
    memcpy(buf, s, n);
    strcpy(buf + n, "...");
    gfx_text(c, f, x, y, buf, color);
}

void gfx_text_center(Canvas *c, const Font *f, int cx, int y, const char *s, uint32_t color) {
    gfx_text(c, f, cx - gfx_text_width(f, s) / 2, y, s, color);
}

void gfx_text_right(Canvas *c, const Font *f, int rx, int y, const char *s, uint32_t color) {
    gfx_text(c, f, rx - gfx_text_width(f, s), y, s, color);
}

int gfx_text_wrap(Canvas *c, const Font *f, int x, int y, int max_w, const char *s, uint32_t color) {
    int line_y = y;
    char line[256];
    while (*s) {
        if (*s == '\n') { s++; line_y += f->line_h + 4; continue; }
        // take as many words as fit
        int best = 0, i = 0;
        while (s[i] && s[i] != '\n' && i < 250) {
            int j = i;
            while (s[j] && s[j] != ' ' && s[j] != '\n') j++;
            memcpy(line, s, j);
            line[j] = 0;
            if (gfx_text_width(f, line) > max_w && best) break;
            best = j;
            i = j;
            if (s[i] == ' ') i++;
        }
        if (!best) best = i ? i : 1;
        memcpy(line, s, best);
        line[best] = 0;
        if (c) gfx_text(c, f, x, line_y, line, color);
        s += best;
        while (*s == ' ') s++;
        if (*s == '\n') s++;
        line_y += f->line_h + 4;
    }
    return line_y - y;
}

// 1280x720 -> 854x480 is a 3:2 shrink, so every 3x3 block of the big picture becomes 2x2.
// Each small pixel is the exact area average: weights 2,1 (or 1,2) across and down, /9.
// Done without divisions or per-pixel index maths; anything else falls back to sampling.
static inline uint32_t mix4(uint32_t a, uint32_t b, uint32_t c2, uint32_t d, int wa, int wb, int wc, int wd) {
    a >>= 8; b >>= 8; c2 >>= 8; d >>= 8;           // pixels -> 0xRRGGBB
    uint32_t rb = (a & 0xFF00FF) * wa + (b & 0xFF00FF) * wb + (c2 & 0xFF00FF) * wc + (d & 0xFF00FF) * wd;
    uint32_t g = (a & 0x00FF00) * wa + (b & 0x00FF00) * wb + (c2 & 0x00FF00) * wc + (d & 0x00FF00) * wd;
    // divide each lane by 9: x * 7282 >> 16 (exact for these ranges, rounded)
    uint32_t r = (((rb >> 16) & 0xFFFF) * 7282 + 32768) >> 16;
    uint32_t bl = ((rb & 0xFFFF) * 7282 + 32768) >> 16;
    uint32_t gg = (((g >> 8) & 0xFFFF) * 7282 + 32768) >> 16;
    return (r << 16) | (gg << 8) | bl;
}

void gfx_downscale_rgbx(const Canvas *src, uint32_t *dst, int dw, int pitch, int y0, int y1) {
    const int sw = src->w;
    for (int y = y0; y < y1; y++) {
        int sy = (y >> 1) * 3 + (y & 1);
        int wy0 = (y & 1) ? 1 : 2, wy1 = 3 - wy0;
        const uint32_t *r0 = src->px + sy * sw, *r1 = r0 + sw;
        uint32_t *d = dst + y * pitch;
        // pairs of output pixels come from 3 source pixels: weights (2,1) then (1,2)
        int x = 0;
        for (int sx = 0; x + 1 < dw; x += 2, sx += 3) {
            int s2 = sx + 2 < sw ? sx + 2 : sw - 1;
            d[x] = (mix4(r0[sx], r0[sx + 1], r1[sx], r1[sx + 1], 2 * wy0, wy0, 2 * wy1, wy1) << 8) | 0xFF;
            d[x + 1] = (mix4(r0[sx + 1], r0[s2], r1[sx + 1], r1[s2], wy0, 2 * wy0, wy1, 2 * wy1) << 8) | 0xFF;
        }
        if (x < dw) {
            int sx = (x >> 1) * 3, s1 = sx + 1 < sw ? sx + 1 : sw - 1;
            d[x] = (mix4(r0[sx], r0[s1], r1[sx], r1[s1], 2 * wy0, wy0, 2 * wy1, wy1) << 8) | 0xFF;
        }
    }
}

void gfx_downscale(const Canvas *src, Canvas *dst) {
    if (src->w * 2 < dst->w * 3 - 2 || src->h * 2 != dst->h * 3) {
        for (int y = 0; y < dst->h; y++)
            for (int x = 0; x < dst->w; x++)
                dst->px[y * dst->w + x] = src->px[(y * src->h / dst->h) * src->w + x * src->w / dst->w];
        return;
    }
    const int sw = src->w;
    for (int y = 0; y < dst->h; y++) {
        int sy = (y >> 1) * 3 + (y & 1);           // first of the two source rows
        int wy0 = (y & 1) ? 1 : 2, wy1 = 3 - wy0;  // their weights
        const uint32_t *r0 = src->px + sy * sw, *r1 = r0 + sw;
        uint32_t *d = dst->px + y * dst->w;
        for (int x = 0; x < dst->w; x++) {
            int sx = (x >> 1) * 3 + (x & 1);
            int sx1 = sx + 1 < sw ? sx + 1 : sw - 1;
            int wx0 = (x & 1) ? 1 : 2, wx1 = 3 - wx0;
            d[x] = (mix4(r0[sx], r0[sx1], r1[sx], r1[sx1], wx0 * wy0, wx1 * wy0, wx0 * wy1, wx1 * wy1) << 8) | 0xFF;
        }
    }
}
