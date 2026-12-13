#include "gfx.h"

#include <math.h>
#include <string.h>

// Mix src over dst. No divisions (they're slow on the Wii U's CPU): red and blue are
// mixed together in one multiply, green in another, with the weight scaled to 0..256.
static inline uint32_t blend(uint32_t dst, uint32_t src, int a) {
    if (a <= 0) return dst;
    if (a >= 255) return src;
    uint32_t w = (uint32_t)a + ((uint32_t)a >> 7), iw = 256 - w;
    uint32_t rb = (((src & 0xFF00FF) * w + (dst & 0xFF00FF) * iw) >> 8) & 0xFF00FF;
    uint32_t g = (((src & 0x00FF00) * w + (dst & 0x00FF00) * iw) >> 8) & 0x00FF00;
    return rb | g;
}

// Fill row[x0..x1) with color at alpha: straight stores when opaque, otherwise the
// colour's share is worked out once for the whole run.
static inline void span(uint32_t *row, int x0, int x1, uint32_t color, int a) {
    if (a <= 0 || x1 <= x0) return;
    if (a >= 255) { for (int i = x0; i < x1; i++) row[i] = color; return; }
    uint32_t w = (uint32_t)a + ((uint32_t)a >> 7), iw = 256 - w;
    uint32_t crb = (color & 0xFF00FF) * w, cg = (color & 0x00FF00) * w;
    for (int i = x0; i < x1; i++) {
        uint32_t d = row[i];
        row[i] = (((crb + (d & 0xFF00FF) * iw) >> 8) & 0xFF00FF) | (((cg + (d & 0x00FF00) * iw) >> 8) & 0x00FF00);
    }
}

static inline void plot(Canvas *c, int x, int y, uint32_t color, int a) {
    if ((unsigned)x >= (unsigned)c->w || (unsigned)y >= (unsigned)c->h) return;
    uint32_t *p = &c->px[y * c->w + x];
    *p = blend(*p, color, a);
}

void gfx_clear(Canvas *c, uint32_t color) {
    for (int i = 0; i < c->w * c->h; i++) c->px[i] = color;
}

void gfx_rect(Canvas *c, int x, int y, int w, int h, uint32_t color, int alpha) {
    int x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y;
    int x1 = x + w > c->w ? c->w : x + w, y1 = y + h > c->h ? c->h : y + h;
    for (int j = y0; j < y1; j++) span(&c->px[j * c->w], x0, x1, color, alpha);
}

// coverage of a pixel by a rounded rect, using distance to the corner circle
static float rr_cover(float px, float py, float x, float y, float w, float h, float r) {
    float cx = px < x + r ? x + r : (px > x + w - r ? x + w - r : px);
    float cy = py < y + r ? y + r : (py > y + h - r ? y + h - r : py);
    float dx = px - cx, dy = py - cy;
    float d = sqrtf(dx * dx + dy * dy) - r;
    // also handle edges
    float ex = fminf(px - x, x + w - px), ey = fminf(py - y, y + h - py);
    float edge = fminf(ex, ey);
    float cov = 0.5f - d;
    if (cov > 1) cov = 1;
    if (edge + 0.5f < cov) cov = edge + 0.5f;
    return cov < 0 ? 0 : (cov > 1 ? 1 : cov);
}

int gfx_radius_pct = 100;

void gfx_round_rect(Canvas *c, int x, int y, int w, int h, int r, uint32_t color, int alpha) {
    if (gfx_radius_pct != 100) r = r * gfx_radius_pct / 100;
    if (r * 2 > w) r = w / 2;
    if (r * 2 > h) r = h / 2;
    int cx0 = x < 0 ? 0 : x, cx1 = x + w > c->w ? c->w : x + w;
    for (int j = y; j < y + h; j++) {
        if (j < 0 || j >= c->h) continue;
        uint32_t *row = &c->px[j * c->w];
        if (j >= y + r && j < y + h - r) { span(row, cx0, cx1, color, alpha); continue; }
        // a corner row: the middle is solid, only the ends need antialiasing
        int m0 = x + r, m1 = x + w - r;
        span(row, m0 < cx0 ? cx0 : m0, m1 > cx1 ? cx1 : m1, color, alpha);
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

void gfx_round_rect_outline(Canvas *c, int x, int y, int w, int h, int r, int t, uint32_t color, int alpha) {
    if (gfx_radius_pct != 100) r = r * gfx_radius_pct / 100;
    if (r * 2 > w) r = w / 2;
    if (r * 2 > h) r = h / 2;
    for (int j = y; j < y + h; j++) {
        if (j < 0 || j >= c->h) continue;
        // the inside of the outline is empty: jump straight across it
        int s0 = x + w, s1 = x + w;
        if (j >= y + t + r && j < y + h - t - r) { s0 = x + t; s1 = x + w - t; }
        else if (j >= y + t && j < y + h - t) { s0 = x + t + r; s1 = x + w - t - r; }
        for (int i = x; i < x + w; i++) {
            if (i == s0 && s1 > s0) { i = s1 - 1; continue; }
            if (i < 0 || i >= c->w) continue;
            float o = rr_cover(i + 0.5f, j + 0.5f, x, y, w, h, r);
            float in = rr_cover(i + 0.5f, j + 0.5f, x + t, y + t, w - 2 * t, h - 2 * t, r > t ? r - t : 0);
            float cov = o - in;
            if (cov > 0) plot(c, i, j, color, (int)(alpha * cov));
        }
    }
}

void gfx_circle(Canvas *c, float cx, float cy, float r, uint32_t color, int alpha) {
    int x0 = (int)floorf(cx - r - 1), x1 = (int)ceilf(cx + r + 1);
    int y0 = (int)floorf(cy - r - 1), y1 = (int)ceilf(cy + r + 1);
    for (int j = y0; j <= y1; j++)
        for (int i = x0; i <= x1; i++) {
            float dx = i + 0.5f - cx, dy = j + 0.5f - cy;
            float cov = r + 0.5f - sqrtf(dx * dx + dy * dy);
            if (cov <= 0) continue;
            if (cov > 1) cov = 1;
            plot(c, i, j, color, (int)(alpha * cov));
        }
}

void gfx_line(Canvas *c, float x0, float y0, float x1, float y1, float th, uint32_t color, int alpha) {
    float minx = fminf(x0, x1) - th, maxx = fmaxf(x0, x1) + th;
    float miny = fminf(y0, y1) - th, maxy = fmaxf(y0, y1) + th;
    float dx = x1 - x0, dy = y1 - y0, len2 = dx * dx + dy * dy;
    float hw = th / 2;
    for (int j = (int)miny; j <= (int)maxy; j++)
        for (int i = (int)minx; i <= (int)maxx; i++) {
            float px = i + 0.5f, py = j + 0.5f;
            float t = len2 > 0 ? ((px - x0) * dx + (py - y0) * dy) / len2 : 0;
            if (t < 0) t = 0;
            if (t > 1) t = 1;
            float qx = x0 + t * dx - px, qy = y0 + t * dy - py;
            float cov = hw + 0.5f - sqrtf(qx * qx + qy * qy);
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
    // round caps at both ends
    float ex = cx + r * cosf(a0 + sweep), ey = cy + r * sinf(a0 + sweep);
    for (int j = y0; j <= y1; j++)
        for (int i = x0; i <= x1; i++) {
            float dx = i + 0.5f - cx, dy = j + 0.5f - cy;
            float d = sqrtf(dx * dx + dy * dy);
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
                float cap = hw + 0.5f - sqrtf(qx * qx + qy * qy);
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
        for (int j = 0; j < g->h; j++)
            for (int i = 0; i < g->w; i++) {
                int a = b[j * g->w + i];
                if (a) plot(c, x + g->xoff + i, y + g->yoff + j, color, a);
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
            d[x] = mix4(r0[sx], r0[sx1], r1[sx], r1[sx1], wx0 * wy0, wx1 * wy0, wx0 * wy1, wx1 * wy1);
        }
    }
}
