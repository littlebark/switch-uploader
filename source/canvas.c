#include "canvas.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wsign-compare"
#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_truetype.h"
#pragma GCC diagnostic pop

static unsigned char *g_ttf = NULL;
static stbtt_fontinfo g_font;
static int g_font_ok = 0;

/* ------------------------------------------------------------------ */
/* font                                                                 */
/* ------------------------------------------------------------------ */

#define MAX_GSET 32

typedef struct {
    unsigned char *bmp;
    short w, h, xoff, yoff, adv;
    unsigned char ok;
} Glyph;

typedef struct {
    int psize;
    float scale;
    float asc, desc, gap;
    Glyph g[96]; /* ASCII 32..127 */
} GSet;

static GSet g_gsets[MAX_GSET];
static int g_ngset = 0;

int canvas_init(void)
{
    FILE *f = fopen("romfs:/Roboto-Regular.ttf", "rb");
    if (!f)
        return -1;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0 || sz > 4 * 1024 * 1024) {
        fclose(f);
        return -1;
    }
    g_ttf = (unsigned char *)malloc((size_t)sz);
    if (!g_ttf) {
        fclose(f);
        return -1;
    }
    size_t rd = fread(g_ttf, 1, (size_t)sz, f);
    fclose(f);
    if (rd != (size_t)sz)
        return -1;

    int off = stbtt_GetFontOffsetForIndex(g_ttf, 0);
    if (off < 0 || !stbtt_InitFont(&g_font, g_ttf, off))
        return -1;
    g_font_ok = 1;
    return 0;
}

void canvas_shutdown(void)
{
    /* process is about to exit; nothing critical to free */
}

static GSet *get_gset(int psize)
{
    for (int i = 0; i < g_ngset; i++) {
        if (g_gsets[i].psize == psize)
            return &g_gsets[i];
    }
    if (g_ngset >= MAX_GSET)
        return &g_gsets[0];
    GSet *s = &g_gsets[g_ngset++];
    memset(s, 0, sizeof *s);
    s->psize = psize;
    s->scale = stbtt_ScaleForPixelHeight(&g_font, (float)psize);
    int a = 0, d = 0, g = 0;
    stbtt_GetFontVMetrics(&g_font, &a, &d, &g);
    s->asc = a * s->scale;
    s->desc = d * s->scale;
    s->gap = g * s->scale;
    return s;
}

static void ensure_glyph(GSet *s, int cp)
{
    Glyph *g = &s->g[cp - 32];
    if (g->ok)
        return;
    int adv = 0, lsb = 0;
    stbtt_GetCodepointHMetrics(&g_font, cp, &adv, &lsb);
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    stbtt_GetCodepointBitmapBox(&g_font, cp, s->scale, s->scale, &x0, &y0, &x1, &y1);
    g->w = (short)(x1 - x0);
    g->h = (short)(y1 - y0);
    g->xoff = (short)x0;
    g->yoff = (short)y0;
    g->adv = (short)lroundf(adv * s->scale);
    if (g->w > 0 && g->h > 0) {
        g->bmp = (unsigned char *)malloc((size_t)g->w * (size_t)g->h);
        if (g->bmp)
            stbtt_MakeCodepointBitmap(&g_font, g->bmp, g->w, g->h, g->w, s->scale, s->scale, cp);
    }
    g->ok = 1;
}

/* ------------------------------------------------------------------ */
/* canvas                                                               */
/* ------------------------------------------------------------------ */

void canvas_begin(Canvas *c, u32 *fb, u32 stride, int w, int h)
{
    c->fb = fb;
    c->stride = stride;
    c->w = w;
    c->h = h;
    c->s = (float)w / UI_W;
}

static inline u32 blend_px(u32 dst, u32 sr, u32 sg, u32 sb, u32 a)
{
    if (a == 0)
        return dst;
    if (a >= 255)
        return sr | (sg << 8) | (sb << 16) | 0xff000000u;
    u32 dr = dst & 0xff, dg = (dst >> 8) & 0xff, db = (dst >> 16) & 0xff;
    u32 ia = 255 - a;
    u32 r = (sr * a + dr * ia + 127) / 255;
    u32 g = (sg * a + dg * ia + 127) / 255;
    u32 b = (sb * a + db * ia + 127) / 255;
    return r | (g << 8) | (b << 16) | 0xff000000u;
}

void cv_clear(Canvas *c, u32 color)
{
    for (int y = 0; y < c->h; y++) {
        u32 *row = c->fb + (size_t)y * c->stride;
        for (int x = 0; x < c->w; x++)
            row[x] = color;
    }
}

void cv_fill_rect(Canvas *c, float x, float y, float w, float h, u32 color)
{
    float s = c->s;
    int x0 = (int)lroundf(x * s), y0 = (int)lroundf(y * s);
    int x1 = (int)lroundf((x + w) * s), y1 = (int)lroundf((y + h) * s);
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > c->w) x1 = c->w;
    if (y1 > c->h) y1 = c->h;
    if (x0 >= x1 || y0 >= y1)
        return;
    u32 a = (color >> 24) & 0xff;
    u32 r = color & 0xff, g = (color >> 8) & 0xff, b = (color >> 16) & 0xff;
    for (int py = y0; py < y1; py++) {
        u32 *row = c->fb + (size_t)py * c->stride;
        if (a >= 255) {
            for (int px = x0; px < x1; px++)
                row[px] = color;
        } else {
            for (int px = x0; px < x1; px++)
                row[px] = blend_px(row[px], r, g, b, a);
        }
    }
}

/* Signed-distance rounded rectangle. thick <= 0 fills, otherwise draws a ring
   of that thickness (logical px) along the inside of the border. */
static void rr_draw(Canvas *c, float x, float y, float w, float h, float r, float thick, u32 color)
{
    float s = c->s;
    float px = x * s, py = y * s, pw = w * s, ph = h * s, pr = r * s, pt = thick * s;
    int ix0 = (int)floorf(px) - 1, iy0 = (int)floorf(py) - 1;
    int ix1 = (int)ceilf(px + pw) + 1, iy1 = (int)ceilf(py + ph) + 1;
    if (ix0 < 0) ix0 = 0;
    if (iy0 < 0) iy0 = 0;
    if (ix1 > c->w) ix1 = c->w;
    if (iy1 > c->h) iy1 = c->h;
    if (ix0 >= ix1 || iy0 >= iy1)
        return;

    float cx = px + pw * 0.5f, cy = py + ph * 0.5f;
    float hw = pw * 0.5f, hh = ph * 0.5f;
    if (pr > hw) pr = hw;
    if (pr > hh) pr = hh;
    u32 ca = (color >> 24) & 0xff;
    u32 cr = color & 0xff, cg = (color >> 8) & 0xff, cb = (color >> 16) & 0xff;
    int ring = thick > 0.0f;

    for (int py2 = iy0; py2 < iy1; py2++) {
        u32 *row = c->fb + (size_t)py2 * c->stride;
        float qy = fabsf((py2 + 0.5f) - cy) - (hh - pr);
        for (int px2 = ix0; px2 < ix1; px2++) {
            float qx = fabsf((px2 + 0.5f) - cx) - (hw - pr);
            float ax = qx > 0.0f ? qx : 0.0f;
            float ay = qy > 0.0f ? qy : 0.0f;
            float m = qx > qy ? qx : qy;
            float d = sqrtf(ax * ax + ay * ay) + (m < 0.0f ? m : 0.0f) - pr;
            float cov = 0.5f - d;
            if (cov <= 0.0f)
                continue;
            if (cov > 1.0f)
                cov = 1.0f;
            if (ring) {
                float inner = 0.5f + (d + pt);
                if (inner <= 0.0f)
                    continue;
                if (inner < 1.0f)
                    cov *= inner;
            }
            u32 a = (u32)(cov * (float)ca + 0.5f);
            if (a)
                row[px2] = blend_px(row[px2], cr, cg, cb, a);
        }
    }
}

void cv_round_rect(Canvas *c, float x, float y, float w, float h, float r, u32 color)
{
    rr_draw(c, x, y, w, h, r, 0.0f, color);
}

void cv_round_ring(Canvas *c, float x, float y, float w, float h, float r, float thick, u32 color)
{
    rr_draw(c, x, y, w, h, r, thick, color);
}

float cv_text_w(const Canvas *c, float px, const char *text)
{
    if (!g_font_ok || !text)
        return 0.0f;
    int psize = (int)lroundf(px * c->s);
    if (psize < 6) psize = 6;
    GSet *gs = get_gset(psize);
    int total = 0;
    for (const char *p = text; *p; p++) {
        int cp = (unsigned char)*p;
        if (cp < 32 || cp > 127)
            cp = '?';
        ensure_glyph(gs, cp);
        total += gs->g[cp - 32].adv;
    }
    return (float)total / c->s;
}

void cv_text(Canvas *c, float x, float ytop, float px, u32 color, int align, const char *text)
{
    if (!g_font_ok || !text || !*text)
        return;
    float s = c->s;
    int psize = (int)lroundf(px * s);
    if (psize < 6) psize = 6;
    GSet *gs = get_gset(psize);

    int total = 0;
    for (const char *p = text; *p; p++) {
        int cp = (unsigned char)*p;
        if (cp < 32 || cp > 127)
            cp = '?';
        ensure_glyph(gs, cp);
        total += gs->g[cp - 32].adv;
    }

    float px0 = x * s;
    if (align == 1)
        px0 -= total * 0.5f;
    else if (align == 2)
        px0 -= total;
    float baseline = ytop * s + gs->asc;
    int penx = (int)lroundf(px0);
    int basey = (int)lroundf(baseline);

    u32 cr = color & 0xff, cg = (color >> 8) & 0xff, cb = (color >> 16) & 0xff, ca = (color >> 24) & 0xff;

    for (const char *p = text; *p; p++) {
        int cp = (unsigned char)*p;
        if (cp < 32 || cp > 127)
            cp = '?';
        Glyph *g = &gs->g[cp - 32];
        if (g->bmp) {
            int gx = penx + g->xoff, gy = basey + g->yoff;
            for (int yy = 0; yy < g->h; yy++) {
                int dy = gy + yy;
                if (dy < 0 || dy >= c->h)
                    continue;
                u32 *row = c->fb + (size_t)dy * c->stride;
                const unsigned char *src = g->bmp + (size_t)yy * g->w;
                for (int xx = 0; xx < g->w; xx++) {
                    u32 a = src[xx];
                    if (!a)
                        continue;
                    int dx = gx + xx;
                    if (dx < 0 || dx >= c->w)
                        continue;
                    u32 alpha = (a * ca) / 255;
                    row[dx] = blend_px(row[dx], cr, cg, cb, alpha);
                }
            }
        }
        penx += g->adv;
    }
}

void cv_blit_rgb(Canvas *c, float x, float y, float w, float h, const u8 *rgb, int sw, int sh)
{
    if (!rgb || sw <= 0 || sh <= 0)
        return;
    float s = c->s;
    int dx0 = (int)lroundf(x * s), dy0 = (int)lroundf(y * s);
    int dw = (int)lroundf(w * s), dh = (int)lroundf(h * s);
    if (dw <= 0 || dh <= 0)
        return;

    for (int j = 0; j < dh; j++) {
        int dy = dy0 + j;
        if (dy < 0 || dy >= c->h)
            continue;
        float fy = ((float)j + 0.5f) * (float)sh / (float)dh - 0.5f;
        int y0 = (int)floorf(fy);
        float ty = fy - (float)y0;
        int y1 = y0 + 1;
        if (y0 < 0) y0 = 0;
        if (y0 >= sh) y0 = sh - 1;
        if (y1 < 0) y1 = 0;
        if (y1 >= sh) y1 = sh - 1;
        const u8 *r0 = rgb + (size_t)y0 * sw * 3;
        const u8 *r1 = rgb + (size_t)y1 * sw * 3;
        u32 *row = c->fb + (size_t)dy * c->stride;

        for (int i = 0; i < dw; i++) {
            int dx = dx0 + i;
            if (dx < 0 || dx >= c->w)
                continue;
            float fx = ((float)i + 0.5f) * (float)sw / (float)dw - 0.5f;
            int x0 = (int)floorf(fx);
            float tx = fx - (float)x0;
            int x1 = x0 + 1;
            if (x0 < 0) x0 = 0;
            if (x0 >= sw) x0 = sw - 1;
            if (x1 < 0) x1 = 0;
            if (x1 >= sw) x1 = sw - 1;
            const u8 *p00 = r0 + x0 * 3, *p01 = r0 + x1 * 3;
            const u8 *p10 = r1 + x0 * 3, *p11 = r1 + x1 * 3;
            float w00 = (1.0f - tx) * (1.0f - ty), w01 = tx * (1.0f - ty);
            float w10 = (1.0f - tx) * ty, w11 = tx * ty;
            u32 r = (u32)(p00[0] * w00 + p01[0] * w01 + p10[0] * w10 + p11[0] * w11 + 0.5f);
            u32 g = (u32)(p00[1] * w00 + p01[1] * w01 + p10[1] * w10 + p11[1] * w11 + 0.5f);
            u32 b = (u32)(p00[2] * w00 + p01[2] * w01 + p10[2] * w10 + p11[2] * w11 + 0.5f);
            row[dx] = r | (g << 8) | (b << 16) | 0xff000000u;
        }
    }
}

static void draw_line(Canvas *c, float x0, float y0, float x1, float y1, float thick, u32 color)
{
    float s = c->s;
    float ax = x0 * s, ay = y0 * s, bx = x1 * s, by = y1 * s, rad = thick * s * 0.5f;
    int ix0 = (int)floorf(fminf(ax, bx) - rad - 1.0f), iy0 = (int)floorf(fminf(ay, by) - rad - 1.0f);
    int ix1 = (int)ceilf(fmaxf(ax, bx) + rad + 1.0f), iy1 = (int)ceilf(fmaxf(ay, by) + rad + 1.0f);
    if (ix0 < 0) ix0 = 0;
    if (iy0 < 0) iy0 = 0;
    if (ix1 > c->w) ix1 = c->w;
    if (iy1 > c->h) iy1 = c->h;
    float vx = bx - ax, vy = by - ay;
    float len2 = vx * vx + vy * vy;
    u32 ca = (color >> 24) & 0xff;
    u32 cr = color & 0xff, cg = (color >> 8) & 0xff, cb = (color >> 16) & 0xff;
    for (int py = iy0; py < iy1; py++) {
        u32 *row = c->fb + (size_t)py * c->stride;
        for (int px = ix0; px < ix1; px++) {
            float qx = (px + 0.5f) - ax, qy = (py + 0.5f) - ay;
            float t = len2 > 0.0f ? (qx * vx + qy * vy) / len2 : 0.0f;
            if (t < 0.0f) t = 0.0f;
            if (t > 1.0f) t = 1.0f;
            float ddx = qx - t * vx, ddy = qy - t * vy;
            float dist = sqrtf(ddx * ddx + ddy * ddy);
            float cov = 0.5f + rad - dist;
            if (cov <= 0.0f)
                continue;
            if (cov > 1.0f)
                cov = 1.0f;
            u32 a = (u32)(cov * (float)ca + 0.5f);
            if (a)
                row[px] = blend_px(row[px], cr, cg, cb, a);
        }
    }
}

void cv_check(Canvas *c, float x, float y, float size, u32 color)
{
    float t = size * 0.20f;
    draw_line(c, x + size * 0.08f, y + size * 0.52f, x + size * 0.38f, y + size * 0.82f, t, color);
    draw_line(c, x + size * 0.38f, y + size * 0.82f, x + size * 0.92f, y + size * 0.18f, t, color);
}
