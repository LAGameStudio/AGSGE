/*
 * gfx.h - header-only RGB565 drawing for GameStation Go carts.
 *
 * Every function clips to the framebuffer, so callers may draw partly or
 * wholly off screen. Colors are RGB565 (see gsg_rgb()). Functions taking an
 * alpha value (0..255) blend against existing pixels.
 *
 * Usage: include in any number of translation units; all functions are
 * static inline.
 */
#ifndef GSG_GFX_H
#define GSG_GFX_H

#include "gsg.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

#ifdef __cplusplus
extern "C" {
#endif

#include "font8x8.inc"

typedef struct gsgfx {
    uint16_t *fb;
    int w, h, pitch;
} gsgfx;

static inline gsgfx gsgfx_from_host(const gsg_host *host)
{
    gsgfx g;
    g.fb = host->fb;
    g.w = GSG_SCREEN_W;
    g.h = GSG_SCREEN_H;
    g.pitch = host->pitch;
    return g;
}

static inline uint16_t gsgfx_blend(uint16_t dst, uint16_t src, int a)
{
    if (a >= 255) return src;
    if (a <= 0) return dst;
    /* 565 blend in 32-bit with green spread: rrrrr000000bbbbb ... ggggggg */
    uint32_t d = dst, s = src;
    d = (d | (d << 16)) & 0x07E0F81Fu;
    s = (s | (s << 16)) & 0x07E0F81Fu;
    uint32_t a5 = (uint32_t)(a >> 3);
    uint32_t r = (d + (((s - d) * a5) >> 5)) & 0x07E0F81Fu;
    return (uint16_t)(r | (r >> 16));
}

static inline uint16_t gsgfx_add(uint16_t dst, uint16_t src)
{
    int r = ((dst >> 11) & 31) + ((src >> 11) & 31);
    int g = ((dst >> 5) & 63) + ((src >> 5) & 63);
    int b = (dst & 31) + (src & 31);
    if (r > 31) r = 31;
    if (g > 63) g = 63;
    if (b > 31) b = 31;
    return (uint16_t)((r << 11) | (g << 5) | b);
}

static inline uint16_t gsgfx_scale(uint16_t c, int k /* 0..256 */)
{
    int r = ((c >> 11) & 31) * k >> 8;
    int g = ((c >> 5) & 63) * k >> 8;
    int b = (c & 31) * k >> 8;
    return (uint16_t)((r << 11) | (g << 5) | b);
}

static inline void gsgfx_clear(gsgfx *g, uint16_t c)
{
    for (int y = 0; y < g->h; y++) {
        uint16_t *row = g->fb + (size_t)y * g->pitch;
        for (int x = 0; x < g->w; x++) row[x] = c;
    }
}

static inline void gsgfx_pixel(gsgfx *g, int x, int y, uint16_t c)
{
    if ((unsigned)x < (unsigned)g->w && (unsigned)y < (unsigned)g->h)
        g->fb[(size_t)y * g->pitch + x] = c;
}

static inline void gsgfx_pixel_a(gsgfx *g, int x, int y, uint16_t c, int a)
{
    if ((unsigned)x < (unsigned)g->w && (unsigned)y < (unsigned)g->h) {
        uint16_t *p = &g->fb[(size_t)y * g->pitch + x];
        *p = gsgfx_blend(*p, c, a);
    }
}

static inline void gsgfx_pixel_add(gsgfx *g, int x, int y, uint16_t c)
{
    if ((unsigned)x < (unsigned)g->w && (unsigned)y < (unsigned)g->h) {
        uint16_t *p = &g->fb[(size_t)y * g->pitch + x];
        *p = gsgfx_add(*p, c);
    }
}

static inline void gsgfx_rect(gsgfx *g, int x, int y, int w, int h, uint16_t c, int a)
{
    int x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y;
    int x1 = x + w > g->w ? g->w : x + w, y1 = y + h > g->h ? g->h : y + h;
    for (int yy = y0; yy < y1; yy++) {
        uint16_t *row = g->fb + (size_t)yy * g->pitch;
        if (a >= 255)
            for (int xx = x0; xx < x1; xx++) row[xx] = c;
        else
            for (int xx = x0; xx < x1; xx++) row[xx] = gsgfx_blend(row[xx], c, a);
    }
}

static inline void gsgfx_frame(gsgfx *g, int x, int y, int w, int h, uint16_t c)
{
    gsgfx_rect(g, x, y, w, 1, c, 255);
    gsgfx_rect(g, x, y + h - 1, w, 1, c, 255);
    gsgfx_rect(g, x, y, 1, h, c, 255);
    gsgfx_rect(g, x + w - 1, y, 1, h, c, 255);
}

/* Bresenham line; additive blending when add != 0 (good for glow). */
static inline void gsgfx_line(gsgfx *g, int x0, int y0, int x1, int y1, uint16_t c, int add)
{
    int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (int guard = 0; guard < 8192; guard++) {
        if (add) gsgfx_pixel_add(g, x0, y0, c); else gsgfx_pixel(g, x0, y0, c);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static inline void gsgfx_disc(gsgfx *g, int cx, int cy, int r, uint16_t c, int a)
{
    if (r <= 0) return;
    for (int dy = -r; dy <= r; dy++) {
        int y = cy + dy;
        if ((unsigned)y >= (unsigned)g->h) continue;
        int span = 0;
        while ((span + 1) * (span + 1) + dy * dy <= r * r) span++;
        gsgfx_rect(g, cx - span, y, span * 2 + 1, 1, c, a);
    }
}

/* Soft radial glow, additive. Intensity falls off quadratically. */
static inline void gsgfx_glow(gsgfx *g, int cx, int cy, int r, uint16_t c)
{
    if (r <= 0) return;
    int r2 = r * r;
    for (int dy = -r; dy <= r; dy++) {
        int y = cy + dy;
        if ((unsigned)y >= (unsigned)g->h) continue;
        for (int dx = -r; dx <= r; dx++) {
            int d2 = dx * dx + dy * dy;
            if (d2 >= r2) continue;
            int k = 256 - (d2 * 256) / r2;
            k = (k * k) >> 8;
            gsgfx_pixel_add(g, cx + dx, y, gsgfx_scale(c, k));
        }
    }
}

static inline void gsgfx_circle(gsgfx *g, int cx, int cy, int r, uint16_t c)
{
    int x = r, y = 0, err = 1 - r;
    while (x >= y) {
        gsgfx_pixel(g, cx + x, cy + y, c); gsgfx_pixel(g, cx - x, cy + y, c);
        gsgfx_pixel(g, cx + x, cy - y, c); gsgfx_pixel(g, cx - x, cy - y, c);
        gsgfx_pixel(g, cx + y, cy + x, c); gsgfx_pixel(g, cx - y, cy + x, c);
        gsgfx_pixel(g, cx + y, cy - x, c); gsgfx_pixel(g, cx - y, cy - x, c);
        y++;
        if (err < 0) err += 2 * y + 1;
        else { x--; err += 2 * (y - x) + 1; }
    }
}

/* Text: 8x8 glyphs scaled by an integer factor. Returns advance in pixels. */
static inline int gsgfx_text(gsgfx *g, int x, int y, int scale, uint16_t c, const char *s)
{
    int x0 = x;
    if (scale < 1) scale = 1;
    for (; *s; s++) {
        unsigned ch = (unsigned char)*s;
        if (ch == '\n') { x = x0; y += 9 * scale; continue; }
        if (ch > 127) ch = '?';
        const unsigned char *gl = gsg_font8x8[ch];
        for (int row = 0; row < 8; row++)
            for (int col = 0; col < 8; col++)
                if (gl[row] & (1u << col))
                    gsgfx_rect(g, x + col * scale, y + row * scale, scale, scale, c, 255);
        x += 8 * scale;
    }
    return x - x0;
}

static inline int gsgfx_textf(gsgfx *g, int x, int y, int scale, uint16_t c, const char *fmt, ...)
{
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    return gsgfx_text(g, x, y, scale, c, buf);
}

static inline int gsgfx_text_width(const char *s, int scale)
{
    int n = 0;
    for (; *s && *s != '\n'; s++) n++;
    return n * 8 * scale;
}

#ifdef __cplusplus
}
#endif
#endif /* GSG_GFX_H */
