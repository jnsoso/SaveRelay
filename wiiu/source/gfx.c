#include "gfx.h"

#include <math.h>
#include <string.h>

static inline uint32_t blend(uint32_t dst, uint32_t src, int a) {
    if (a <= 0) return dst;
    if (a >= 255) return src;
    int ia = 255 - a;
    uint32_t r = (((src >> 16) & 255) * a + ((dst >> 16) & 255) * ia + 127) / 255;
    uint32_t g = (((src >> 8) & 255) * a + ((dst >> 8) & 255) * ia + 127) / 255;
    uint32_t b = ((src & 255) * a + (dst & 255) * ia + 127) / 255;
    return (r << 16) | (g << 8) | b;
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
    for (int j = y0; j < y1; j++) {
        uint32_t *row = &c->px[j * c->w];
        for (int i = x0; i < x1; i++) row[i] = blend(row[i], color, alpha);
    }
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

void gfx_round_rect(Canvas *c, int x, int y, int w, int h, int r, uint32_t color, int alpha) {
    if (r * 2 > w) r = w / 2;
    if (r * 2 > h) r = h / 2;
    for (int j = y; j < y + h; j++) {
        if (j < 0 || j >= c->h) continue;
        int in_band = (j >= y + r && j < y + h - r);
        for (int i = x; i < x + w; i++) {
            if (i < 0 || i >= c->w) continue;
            if (in_band || (i >= x + r && i < x + w - r)) {
                plot(c, i, j, color, alpha);
            } else {
                float cov = rr_cover(i + 0.5f, j + 0.5f, (float)x, (float)y, (float)w, (float)h, (float)r);
                if (cov > 0) plot(c, i, j, color, (int)(alpha * cov));
            }
        }
    }
}

void gfx_round_rect_outline(Canvas *c, int x, int y, int w, int h, int r, int t, uint32_t color, int alpha) {
    for (int j = y; j < y + h; j++) {
        if (j < 0 || j >= c->h) continue;
        for (int i = x; i < x + w; i++) {
            if (i < 0 || i >= c->w) continue;
            // quick reject of interior
            if (i >= x + t + r && i < x + w - t - r && j >= y + t && j < y + h - t) continue;
            if (j >= y + t + r && j < y + h - t - r && i >= x + t && i < x + w - t) continue;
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

void gfx_downscale(const Canvas *src, Canvas *dst) {
    // area-average box filter, fixed point
    for (int y = 0; y < dst->h; y++) {
        int sy0 = y * src->h / dst->h, sy1 = (y + 1) * src->h / dst->h;
        if (sy1 <= sy0) sy1 = sy0 + 1;
        for (int x = 0; x < dst->w; x++) {
            int sx0 = x * src->w / dst->w, sx1 = (x + 1) * src->w / dst->w;
            if (sx1 <= sx0) sx1 = sx0 + 1;
            uint32_t r = 0, g = 0, b = 0, n = 0;
            for (int j = sy0; j < sy1; j++)
                for (int i = sx0; i < sx1; i++) {
                    uint32_t p = src->px[j * src->w + i];
                    r += (p >> 16) & 255; g += (p >> 8) & 255; b += p & 255; n++;
                }
            dst->px[y * dst->w + x] = ((r / n) << 16) | ((g / n) << 8) | (b / n);
        }
    }
}
