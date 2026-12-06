/*
 * gfx.h - tiny software renderer used for the graphical HOME menu.
 * Draws into an RGB back buffer, then converts regions to the Wii's YUY2
 * framebuffer. No libogc dependency, so it can also be built on a PC.
 */
#ifndef GFX_H
#define GFX_H

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

typedef struct {
    int cw, ch, asc;
    const unsigned char *adv;
    const char *px;
} gfx_font_t;

#include "font.h"

typedef struct { int w, h; uint32_t *px; } gfx_img_t;

/* a HOME menu button */
typedef struct {
    int id;
    const char *label;
    int enabled;
    int x, y, w, h;
} gfx_btn_t;

/* Wii Remote slots shown in the bottom bar */
typedef struct {
    int present[4];
    int bars[4];       /* 0..4 */
} gfx_pads_t;

/* ---------- basics ---------- */

static inline uint32_t gfx_rgb(int r, int g, int b)
{
    return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

static inline int gfx_alloc(gfx_img_t *im, int w, int h)
{
    im->w = w;
    im->h = h;
    im->px = (uint32_t *)malloc(sizeof(uint32_t) * (size_t)w * (size_t)h);
    if (im->px) memset(im->px, 0, sizeof(uint32_t) * (size_t)w * (size_t)h);
    return im->px != NULL;
}

/* mix a -> b, t = 0..255 (weight of b) */
static inline uint32_t gfx_mix(uint32_t a, uint32_t b, int t)
{
    if (t <= 0) return a;
    if (t >= 255) return b;
    int ar = (a >> 16) & 255, ag = (a >> 8) & 255, ab = a & 255;
    int br = (b >> 16) & 255, bg = (b >> 8) & 255, bb = b & 255;
    return gfx_rgb((ar * (255 - t) + br * t) / 255,
                   (ag * (255 - t) + bg * t) / 255,
                   (ab * (255 - t) + bb * t) / 255);
}

static inline void gfx_plot(gfx_img_t *im, int x, int y, uint32_t c, int a)
{
    if (x < 0 || y < 0 || x >= im->w || y >= im->h || a <= 0) return;
    uint32_t *p = &im->px[y * im->w + x];
    *p = (a >= 255) ? c : gfx_mix(*p, c, a);
}

static inline void gfx_fill_rect(gfx_img_t *im, int x, int y, int w, int h, uint32_t c)
{
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++)
            gfx_plot(im, x + i, y + j, c, 255);
}

static inline void gfx_vgrad(gfx_img_t *im, int x, int y, int w, int h, uint32_t c1, uint32_t c2)
{
    for (int j = 0; j < h; j++) {
        uint32_t c = h > 1 ? gfx_mix(c1, c2, j * 255 / (h - 1)) : c1;
        for (int i = 0; i < w; i++)
            gfx_plot(im, x + i, y + j, c, 255);
    }
}

/* anti-aliased rounded rectangle with a vertical gradient; alpha 0..255 */
static inline void gfx_round_rect(gfx_img_t *im, int x, int y, int w, int h, int r,
                                  uint32_t ctop, uint32_t cbot, int alpha)
{
    if (w <= 0 || h <= 0) return;
    if (r * 2 > h) r = h / 2;
    if (r * 2 > w) r = w / 2;
    for (int j = 0; j < h; j++) {
        int py = y + j;
        if (py < 0 || py >= im->h) continue;
        uint32_t c = h > 1 ? gfx_mix(ctop, cbot, j * 255 / (h - 1)) : ctop;
        for (int i = 0; i < w; i++) {
            int px = x + i;
            if (px < 0 || px >= im->w) continue;
            float fx = i + 0.5f, fy = j + 0.5f;
            float cx = 0, cy = 0;
            int cornerx = 0, cornery = 0;
            if (fx < r)          { cx = (float)r;       cornerx = 1; }
            else if (fx > w - r) { cx = (float)(w - r); cornerx = 1; }
            if (fy < r)          { cy = (float)r;       cornery = 1; }
            else if (fy > h - r) { cy = (float)(h - r); cornery = 1; }
            int cov = 255;
            if (cornerx && cornery) {
                float dx = fx - cx, dy = fy - cy;
                float d = sqrtf(dx * dx + dy * dy);
                float cv = (float)r - d + 0.5f;
                if (cv <= 0.0f) continue;
                if (cv < 1.0f) cov = (int)(cv * 255.0f);
            }
            gfx_plot(im, px, py, c, cov * alpha / 255);
        }
    }
}

/* ---------- text ---------- */

static inline int gfx_hexv(char c)
{
    return (c >= 'a') ? c - 'a' + 10 : (c >= 'A' ? c - 'A' + 10 : c - '0');
}

static inline int gfx_text_width(const gfx_font_t *f, const char *s)
{
    int w = 0;
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c < 32 || c > 126) c = '?';
        w += f->adv[c - 32];
    }
    return w;
}

/* y = top of the text cell */
static inline void gfx_text(gfx_img_t *im, const gfx_font_t *f, int x, int y,
                            const char *s, uint32_t col)
{
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c < 32 || c > 126) c = '?';
        const char *g = f->px + (size_t)(c - 32) * f->cw * f->ch;
        for (int j = 0; j < f->ch; j++)
            for (int i = 0; i < f->cw; i++) {
                char h = g[j * f->cw + i];
                if (h == '0') continue;
                gfx_plot(im, x + i - 1, y + j, col, gfx_hexv(h) * 17);
            }
        x += f->adv[c - 32];
    }
}

static inline void gfx_text_center(gfx_img_t *im, const gfx_font_t *f, int cx, int y,
                                   const char *s, uint32_t col)
{
    gfx_text(im, f, cx - gfx_text_width(f, s) / 2, y, s, col);
}

/* ---------- pointer (hand) ---------- */

#define GFX_CUR_W 17
#define GFX_CUR_H 18
#define GFX_CUR_HX 6
#define GFX_CUR_HY 0
#define GFX_CUR_SCALE 2

static const char *gfx_cursor_rows[GFX_CUR_H] = {
    "......XX.........",
    ".....XooX........",
    ".....XooX........",
    ".....XooX........",
    ".....XooXXX......",
    ".....XooXooXXX...",
    ".XXX.XooXooXooXX.",
    "XooXXXooooooooooX",
    "XoooXooooooooooX.",
    ".XooXooooooooooX.",
    "..XoooooooooooX..",
    "..XoooooooooooX..",
    "...XooooooooooX..",
    "...XooooooooooX..",
    "....XoooooooooX..",
    ".....XoooooooX...",
    "......XooooooX...",
    "......XXXXXXXX...",
};

static inline void gfx_cursor_bounds(int x, int y, int *rx, int *ry, int *rw, int *rh)
{
    *rx = x - GFX_CUR_HX * GFX_CUR_SCALE;
    *ry = y - GFX_CUR_HY * GFX_CUR_SCALE;
    *rw = GFX_CUR_W * GFX_CUR_SCALE;
    *rh = GFX_CUR_H * GFX_CUR_SCALE;
}

static inline void gfx_cursor(gfx_img_t *im, int x, int y)
{
    int ox, oy, w, h;
    gfx_cursor_bounds(x, y, &ox, &oy, &w, &h);
    for (int j = 0; j < GFX_CUR_H; j++)
        for (int i = 0; i < GFX_CUR_W; i++) {
            char c = gfx_cursor_rows[j][i];
            if (c == '.') continue;
            uint32_t col = (c == 'X') ? gfx_rgb(0x1c, 0x26, 0x30) : gfx_rgb(0xff, 0xff, 0xff);
            for (int sy = 0; sy < GFX_CUR_SCALE; sy++)
                for (int sx = 0; sx < GFX_CUR_SCALE; sx++)
                    gfx_plot(im, ox + i * GFX_CUR_SCALE + sx, oy + j * GFX_CUR_SCALE + sy, col, 255);
        }
}

/* ---------- Wii-style widgets ---------- */

static inline void gfx_button(gfx_img_t *im, const gfx_btn_t *b, int selected)
{
    int r = b->h / 2 - 2;
    if (r < 6) r = 6;

    if (selected && b->enabled) {
        gfx_round_rect(im, b->x - 7, b->y - 7, b->w + 14, b->h + 14, r + 7, gfx_rgb(0x2a, 0xa8, 0xff), gfx_rgb(0x2a, 0xa8, 0xff), 55);
        gfx_round_rect(im, b->x - 4, b->y - 4, b->w + 8, b->h + 8, r + 4, gfx_rgb(0x3c, 0xc0, 0xff), gfx_rgb(0x3c, 0xc0, 0xff), 90);
    }

    uint32_t border, top, bot, text;
    if (!b->enabled) {
        border = gfx_rgb(0x70, 0x74, 0x78);
        top = gfx_rgb(0xb8, 0xbc, 0xc0);
        bot = gfx_rgb(0x8c, 0x90, 0x94);
        text = gfx_rgb(0x66, 0x6a, 0x6e);
    } else if (selected) {
        border = gfx_rgb(0x1e, 0x8c, 0xe0);
        top = gfx_rgb(0xff, 0xff, 0xff);
        bot = gfx_rgb(0xb4, 0xe0, 0xfa);
        text = gfx_rgb(0x1c, 0x6a, 0xb4);
    } else {
        border = gfx_rgb(0x62, 0x8c, 0xb4);
        top = gfx_rgb(0xff, 0xff, 0xff);
        bot = gfx_rgb(0xd2, 0xe2, 0xf0);
        text = gfx_rgb(0x4a, 0x7c, 0xaa);
    }

    gfx_round_rect(im, b->x, b->y, b->w, b->h, r, border, border, 255);
    gfx_round_rect(im, b->x + 2, b->y + 2, b->w - 4, b->h - 4, r - 2, top, bot, 255);

    const gfx_font_t *f = &font_big;
    int tw = gfx_text_width(f, b->label);
    if (tw > b->w - 24) f = &font_small;
    int ty = b->y + (b->h - f->ch) / 2;
    gfx_text_center(im, f, b->x + b->w / 2, ty, b->label, text);
}

/* the "Close" button with the little home icon */
static inline void gfx_close_button(gfx_img_t *im, const gfx_btn_t *b, int selected)
{
    int r = b->h / 2;
    if (selected) {
        gfx_round_rect(im, b->x - 6, b->y - 6, b->w + 12, b->h + 12, r + 6, gfx_rgb(0x2a, 0xa8, 0xff), gfx_rgb(0x2a, 0xa8, 0xff), 55);
        gfx_round_rect(im, b->x - 3, b->y - 3, b->w + 6, b->h + 6, r + 3, gfx_rgb(0x3c, 0xc0, 0xff), gfx_rgb(0x3c, 0xc0, 0xff), 90);
    }
    uint32_t border = selected ? gfx_rgb(0x1e, 0x8c, 0xe0) : gfx_rgb(0x62, 0x8c, 0xb4);
    uint32_t bot = selected ? gfx_rgb(0xb4, 0xe0, 0xfa) : gfx_rgb(0xd2, 0xe2, 0xf0);
    uint32_t text = selected ? gfx_rgb(0x1c, 0x6a, 0xb4) : gfx_rgb(0x4a, 0x7c, 0xaa);

    gfx_round_rect(im, b->x, b->y, b->w, b->h, r, border, border, 255);
    gfx_round_rect(im, b->x + 2, b->y + 2, b->w - 4, b->h - 4, r - 2, gfx_rgb(255, 255, 255), bot, 255);

    /* home icon: circle + little house */
    int d = b->h - 10;
    int ix = b->x + 6, iy = b->y + 5;
    gfx_round_rect(im, ix, iy, d, d, d / 2, border, border, 255);
    gfx_round_rect(im, ix + 2, iy + 2, d - 4, d - 4, d / 2 - 2, gfx_rgb(255, 255, 255), gfx_rgb(0xe6, 0xf0, 0xf8), 255);
    int cx = ix + d / 2, cy = iy + d / 2;
    uint32_t hc = border;
    for (int i = 0; i < 6; i++)                       /* roof */
        gfx_fill_rect(im, cx - i, cy - 6 + i, 2 * i + 1, 1, hc);
    gfx_fill_rect(im, cx - 4, cy, 9, 5, hc);          /* body */
    gfx_fill_rect(im, cx - 1, cy + 2, 3, 3, gfx_rgb(255, 255, 255)); /* door */

    int tx = b->x + 6 + d + (b->w - 6 - d - 6) / 2;
    gfx_text_center(im, &font_big, tx, b->y + (b->h - font_big.ch) / 2, b->label, text);
}

static inline void gfx_battery_slot(gfx_img_t *im, int x, int y, int present, int bars)
{
    for (int i = 0; i < 4; i++) {
        int bx = x + i * 11;
        uint32_t c;
        if (!present)          c = gfx_rgb(0x2a, 0x2e, 0x32);
        else if (i < bars)     c = (bars <= 1) ? gfx_rgb(0xe8, 0x50, 0x40) : gfx_rgb(0x4c, 0xd8, 0xe8);
        else                   c = gfx_rgb(0x34, 0x3a, 0x40);
        gfx_round_rect(im, bx, y, 8, 15, 2, c, c, 255);
    }
}

/* ---------- HOME menu scene ---------- */

/* b[0] is Close; b[1..n-1] are the big buttons */
static inline void gfx_home_layout(int sw, int sh, gfx_btn_t *b, int n)
{
    float sc = sw / 640.0f;
    int bw = (int)(250 * sc), bh = (int)(62 * sc), gap = (int)(36 * sc);

    b[0].w = (int)(132 * sc);
    b[0].h = (int)(40 * sc);
    b[0].x = sw - b[0].w - (int)(24 * sc);
    b[0].y = (int)(16 * sc);

    int m = n - 1;
    int y1 = sh * 27 / 100;
    int y2 = y1 + bh + gap;

    for (int i = 1; i < n; i++) {
        gfx_btn_t *p = &b[i];
        p->h = bh;
        p->w = bw;
        if (m == 1) {
            p->x = (sw - bw) / 2;
            p->y = y1;
        } else if (i == 1) {
            p->x = sw / 2 - gap / 2 - bw;
            p->y = y1;
        } else if (i == 2) {
            p->x = sw / 2 + gap / 2;
            p->y = y1;
        } else {
            p->w = bw * 115 / 100;
            p->x = (sw - p->w) / 2;
            p->y = y2;
        }
    }
}

static inline void gfx_home_scene(gfx_img_t *im, const gfx_btn_t *b, int n, int sel,
                                  const char *caption, const gfx_pads_t *pads)
{
    int sw = im->w, sh = im->h;
    float sc = sw / 640.0f;
    int bar_h = (int)(112 * sc);

    /* background */
    gfx_vgrad(im, 0, 0, sw, sh - bar_h, gfx_rgb(0x2a, 0x30, 0x37), gfx_rgb(0x0c, 0x0e, 0x11));
    for (int y = 0; y < sh - bar_h; y += 4)
        for (int x = 0; x < sw; x++)
            gfx_plot(im, x, y, gfx_rgb(255, 255, 255), 7);

    /* title */
    gfx_text(im, &font_big, (int)(30 * sc) + 1, (int)(22 * sc) + 1, "HOME Menu", gfx_rgb(0, 0, 0));
    gfx_text(im, &font_big, (int)(30 * sc), (int)(22 * sc), "HOME Menu", gfx_rgb(0xf4, 0xf8, 0xfc));

    /* buttons (draw the selected one last so its glow stays on top) */
    for (int pass = 0; pass < 2; pass++)
        for (int i = 0; i < n; i++) {
            if ((i == sel) != (pass == 1)) continue;
            if (i == 0) gfx_close_button(im, &b[i], i == sel);
            else        gfx_button(im, &b[i], i == sel);
        }

    /* bottom bar */
    int by = sh - bar_h;
    gfx_vgrad(im, 0, by, sw, bar_h, gfx_rgb(0x22, 0x26, 0x2b), gfx_rgb(0x08, 0x09, 0x0a));
    gfx_fill_rect(im, 0, by, sw, 1, gfx_rgb(0x58, 0x60, 0x68));

    int cw = (int)(392 * sc), chh = (int)(36 * sc);
    int cx = (sw - cw) / 2, cy = by + (int)(14 * sc);
    gfx_round_rect(im, cx - 1, cy - 1, cw + 2, chh + 2, chh / 2 + 1, gfx_rgb(0x60, 0x68, 0x70), gfx_rgb(0x40, 0x46, 0x4c), 255);
    gfx_round_rect(im, cx, cy, cw, chh, chh / 2, gfx_rgb(0x0a, 0x0c, 0x0e), gfx_rgb(0x16, 0x19, 0x1c), 255);

    int slot_w = (cw - 24) / 4;
    for (int i = 0; i < 4; i++) {
        int sx = cx + 16 + i * slot_w;
        char lab[4] = { 'P', (char)('1' + i), 0, 0 };
        uint32_t lc = pads->present[i] ? gfx_rgb(0xf0, 0xf4, 0xf8) : gfx_rgb(0x70, 0x76, 0x7c);
        gfx_text(im, &font_small, sx, cy + (chh - font_small.ch) / 2, lab, lc);
        gfx_battery_slot(im, sx + 26, cy + (chh - 15) / 2, pads->present[i], pads->bars[i]);
    }

    /* little remote icon */
    int rx = cx - 30, ry = cy - 2;
    gfx_round_rect(im, rx, ry, 17, 44, 6, gfx_rgb(0xff, 0xff, 0xff), gfx_rgb(0xc8, 0xd0, 0xd8), 255);
    gfx_round_rect(im, rx + 5, ry + 5, 7, 7, 3, gfx_rgb(0xd8, 0x40, 0x38), gfx_rgb(0xd8, 0x40, 0x38), 255);
    gfx_round_rect(im, rx + 4, ry + 17, 9, 9, 4, gfx_rgb(0x58, 0x60, 0x68), gfx_rgb(0x58, 0x60, 0x68), 255);
    gfx_round_rect(im, rx + 6, ry + 31, 5, 5, 2, gfx_rgb(0x90, 0x98, 0xa0), gfx_rgb(0x90, 0x98, 0xa0), 255);

    /* caption */
    const gfx_font_t *f = &font_big;
    if (gfx_text_width(f, caption) > sw - 40) f = &font_small;
    gfx_text_center(im, f, sw / 2, cy + chh + (int)(10 * sc), caption, gfx_rgb(0xf4, 0xf8, 0xfc));
}

/* ---------- picking ---------- */

static inline int gfx_hit(const gfx_btn_t *b, int n, int x, int y)
{
    for (int i = 0; i < n; i++)
        if (x >= b[i].x && x < b[i].x + b[i].w && y >= b[i].y && y < b[i].y + b[i].h)
            return i;
    return -1;
}

/* nearest button in a direction (dx,dy in -1..1); returns sel if none */
static inline int gfx_nav(const gfx_btn_t *b, int n, int sel, int dx, int dy)
{
    int cx = b[sel].x + b[sel].w / 2, cy = b[sel].y + b[sel].h / 2;
    int best = -1, bd = 0x7fffffff;
    for (int i = 0; i < n; i++) {
        if (i == sel) continue;
        int ox = b[i].x + b[i].w / 2 - cx, oy = b[i].y + b[i].h / 2 - cy;
        int along = dx * ox + dy * oy;
        if (along <= 0) continue;
        int across = dx ? abs(oy) : abs(ox);
        int d = along + 2 * across;
        if (d < bd) { bd = d; best = i; }
    }
    return best >= 0 ? best : sel;
}

/* ---------- Wii framebuffer (YUY2) ---------- */

static inline void gfx_to_xfb(const gfx_img_t *im, uint32_t *xfb, int stride_words,
                              int x, int y, int w, int h)
{
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > im->w) w = im->w - x;
    if (y + h > im->h) h = im->h - y;
    if (w <= 0 || h <= 0) return;

    int x0 = x & ~1;
    int x1 = (x + w + 1) & ~1;
    if (x1 > im->w) x1 = im->w;

    for (int j = y; j < y + h; j++) {
        const uint32_t *src = im->px + (size_t)j * im->w;
        uint32_t *dst = xfb + (size_t)j * stride_words;
        for (int i = x0; i < x1; i += 2) {
            uint32_t p0 = src[i], p1 = src[i + 1];
            int r0 = (p0 >> 16) & 255, g0 = (p0 >> 8) & 255, b0 = p0 & 255;
            int r1 = (p1 >> 16) & 255, g1 = (p1 >> 8) & 255, b1 = p1 & 255;
            int y0 = ((66 * r0 + 129 * g0 + 25 * b0 + 128) >> 8) + 16;
            int y1 = ((66 * r1 + 129 * g1 + 25 * b1 + 128) >> 8) + 16;
            int r = (r0 + r1) >> 1, g = (g0 + g1) >> 1, b = (b0 + b1) >> 1;
            int cb = ((-38 * r - 74 * g + 112 * b + 128) >> 8) + 128;
            int cr = ((112 * r - 94 * g - 18 * b + 128) >> 8) + 128;
            dst[i >> 1] = ((uint32_t)y0 << 24) | ((uint32_t)cb << 16) | ((uint32_t)y1 << 8) | (uint32_t)cr;
        }
    }
}

#endif /* GFX_H */