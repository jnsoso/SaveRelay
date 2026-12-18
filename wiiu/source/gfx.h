// Small software renderer: anti-aliased rounded rects, circles and text into a 32-bit canvas.
// Pure C, no console APIs, so the exact same UI can be rendered on a PC for screenshots.
#pragma once
#include <stdint.h>

typedef struct {
    int w, h;
    uint32_t *px;      // 0xRRGGBBAA (the Wii U screen format; alpha is always 0xFF)
    int top;           // rows above this are left alone (with h: draw just one band of rows)
} Canvas;

// A colour (0xRRGGBB) as a pixel.
#define GFX_PX(rgb) ((((uint32_t)(rgb)) << 8) | 0xFFu)

// Work out the tables the drawing uses. Call once at start-up, before drawing.
void gfx_init(void);

typedef struct {
    int off;           // offset into bits
    int w, h;
    int xoff, yoff;    // from pen position (top of line) to bitmap top-left
    int adv;
} Glyph;

typedef struct {
    int size;
    int ascent;
    int line_h;
    const Glyph *glyphs;   // ASCII 32..126
    const uint8_t *bits;
} Font;

extern const Font font_small, font_body, font_bold, font_title, font_huge;

void gfx_clear(Canvas *c, uint32_t color);
// About to overwrite all n pixels of row: on the Wii U this skips reading them from memory first.
void gfx_fresh_row(uint32_t *row, int n);
void gfx_rect(Canvas *c, int x, int y, int w, int h, uint32_t color, int alpha);
// Corner roundness for every rounded rect, in percent (themes: 35 sharp, 100 normal, 150 round).
extern int gfx_radius_pct;
void gfx_round_rect(Canvas *c, int x, int y, int w, int h, int r, uint32_t color, int alpha);
// The same, but leaving the box hx,hy,hw,hh untouched (e.g. a shadow under something opaque).
void gfx_round_rect_around(Canvas *c, int x, int y, int w, int h, int r, uint32_t color, int alpha,
                           int hx, int hy, int hw, int hh);
// Opaque, with each row its own colour: row_rgb[y] for canvas row y.
void gfx_round_rect_rows(Canvas *c, int x, int y, int w, int h, int r, const uint32_t *row_rgb);
void gfx_round_rect_outline(Canvas *c, int x, int y, int w, int h, int r, int thick, uint32_t color, int alpha);
void gfx_circle(Canvas *c, float cx, float cy, float r, uint32_t color, int alpha);
// A soft glowing dot: strongest in the middle, fading to nothing at radius r.
void gfx_soft_dot(Canvas *c, float cx, float cy, float r, uint32_t color, int alpha);
// Add colour (0xRRGGBB, scaled by k/256) onto row[x0..x1): light adding up, like a glow.
void gfx_add_span(uint32_t *row, int x0, int x1, uint32_t color, int k);
void gfx_line(Canvas *c, float x0, float y0, float x1, float y1, float thick, uint32_t color, int alpha);
// An alpha mask (mw x mh, 0..255) stretched over the box at (x, y), size w x h, in one colour.
void gfx_mask(Canvas *c, const uint8_t *mask, int mw, int mh, float x, float y, float w, float h, uint32_t color, int alpha);
// Anti-aliased ring stroke from angle a0 sweeping `sweep` radians clockwise (0 = 3 o'clock).
// fade > 0 makes the start of the arc fade out over that fraction of it (a spinner's tail).
void gfx_arc(Canvas *c, float cx, float cy, float r, float thick, float a0, float sweep,
             float fade, uint32_t color, int alpha);

// Text. y is the top of the line box. Returns the x after the last glyph.
int  gfx_text(Canvas *c, const Font *f, int x, int y, const char *s, uint32_t color);
int  gfx_text_width(const Font *f, const char *s);
// Draw text cut to max_w pixels, adding "..." if it doesn't fit.
void gfx_text_fit(Canvas *c, const Font *f, int x, int y, int max_w, const char *s, uint32_t color);
void gfx_text_center(Canvas *c, const Font *f, int cx, int y, const char *s, uint32_t color);
void gfx_text_right(Canvas *c, const Font *f, int rx, int y, const char *s, uint32_t color);
// Word-wrapped text. Returns the height used.
int  gfx_text_wrap(Canvas *c, const Font *f, int x, int y, int max_w, const char *s, uint32_t color);

// Downscale a canvas into another (box filter) - used for the GamePad screen.
void gfx_downscale(const Canvas *src, Canvas *dst);
// Same 3:2 downscale, but rows [y0, y1) written straight into a screen buffer of the given pitch,
// (the same 0xRRGGBBAA format).
void gfx_downscale_rgbx(const Canvas *src, uint32_t *dst, int dw, int pitch, int y0, int y1);
