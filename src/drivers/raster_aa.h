/* raster_aa.h -- shared analytic-coverage raster engine for the
 * truecolor raster drivers (/PNG, /PPM).
 *
 * The context holds a premultiplied RGBA buffer with row 0 at the
 * BOTTOM (writers emit rows top-down).  Geometry primitives take
 * GRPCKG device coordinates (y up, an integer coordinate addresses the
 * pixel center; the engine applies the +0.5 itself).  Per-pixel
 * primitives (glyph blending, image rows) take pixel indices directly.
 *
 * Coverage: a stroke is the band swept by the current pen along the
 * segment, alpha = clamp(halfwidth + 0.5 - distance, 0, 1) per pixel
 * (256 levels, sub-pixel widths); polygon fills evaluate 8 sub-
 * scanlines per pixel row with exact inside-span overlap along x.
 * Index 0 on a transparent context erases toward transparent.
 */
#ifndef PGPLOT_RASTER_AA_H
#define PGPLOT_RASTER_AA_H

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define PNR_NC 256
#define PNR_FILL_SUB 8

typedef struct {
    int w, h;
    unsigned char *px;          /* premultiplied RGBA, row 0 = bottom */
    unsigned char ctable[PNR_NC * 3];
    int cindex;
    int trans;                  /* index 0 paints transparency */
    float dpi;
    float lw_px;
} pnr_ctx;

/* Per-pixel blend of opaque ink with a 0..255 coverage, in pixel-index
 * coordinates.  rgb == NULL erases toward transparent. */
static inline void pnr_blend_px(pnr_ctx *c, int x, int y,
                                const unsigned char *rgb, int cov)
{
    unsigned char *p = &c->px[(y * c->w + x) * 4];
    int ia = 255 - cov;

    if (rgb == NULL) {
        p[0] = (unsigned char)((p[0] * ia + 127) / 255);
        p[1] = (unsigned char)((p[1] * ia + 127) / 255);
        p[2] = (unsigned char)((p[2] * ia + 127) / 255);
        p[3] = (unsigned char)((p[3] * ia + 127) / 255);
        return;
    }
    p[0] = (unsigned char)((rgb[0] * cov + p[0] * ia + 127) / 255);
    p[1] = (unsigned char)((rgb[1] * cov + p[1] * ia + 127) / 255);
    p[2] = (unsigned char)((rgb[2] * cov + p[2] * ia + 127) / 255);
    p[3] = (unsigned char)((255 * cov + p[3] * ia + 127) / 255);
}

static const unsigned char *pnr_ink(pnr_ctx *c, int idx)
{
    return (c->trans && idx == 0) ? NULL : &c->ctable[idx * 3];
}

/* Allocate the buffer and clear it: opaque color 0, or fully
 * transparent when trans is set.  Returns 0 on allocation failure. */
static inline int pnr_set_size(pnr_ctx *c, int w, int h)
{
    int x, y;
    c->w = w;
    c->h = h;
    c->px = malloc((size_t)w * (size_t)h * 4);
    if (c->px == NULL)
        return 0;
    if (c->trans) {
        memset(c->px, 0, (size_t)w * (size_t)h * 4);
    } else {
        for (y = 0; y < h; y++)
            for (x = 0; x < w; x++) {
                unsigned char *p = &c->px[((size_t)y * w + x) * 4];
                p[0] = c->ctable[0];
                p[1] = c->ctable[1];
                p[2] = c->ctable[2];
                p[3] = 255;
            }
    }
    return 1;
}

static inline void pnr_free(pnr_ctx *c)
{
    free(c->px);
    c->px = NULL;
}

static inline void pnr_set_crep(pnr_ctx *c, int i, float r, float g,
                                float b)
{
    if (i < 0 || i >= PNR_NC)
        return;
    c->ctable[i * 3 + 0] = (unsigned char)(r * 255.0f);
    c->ctable[i * 3 + 1] = (unsigned char)(g * 255.0f);
    c->ctable[i * 3 + 2] = (unsigned char)(b * 255.0f);
}

static inline void pnr_set_index(pnr_ctx *c, int i)
{
    if (i >= 0 && i < PNR_NC)
        c->cindex = i;
}

/* Line width in PGPLOT units (0.005 in each) at the context dpi. */
static inline void pnr_set_lw_units(pnr_ctx *c, int units)
{
    if (units < 1)
        units = 1;
    c->lw_px = 0.005f * c->dpi * (float)units;
}

/* Stroke: the band swept by a pen of the given half-width along the
 * segment; a zero-length segment is a round dot.  Device coords. */
static inline void pnr_stroke_h(pnr_ctx *c, float x0, float y0,
                                float x1, float y1, float halfw)
{
    const unsigned char *rgb = pnr_ink(c, c->cindex);
    float minx, miny, maxx, maxy, dx, dy, lensq;
    int xa, xb, ya, yb, px, py;

    if (c->px == NULL || halfw <= 0.0f)
        return;
    x0 += 0.5f;
    y0 += 0.5f;
    x1 += 0.5f;
    y1 += 0.5f;
    minx = (x0 < x1 ? x0 : x1) - halfw - 1.0f;
    maxx = (x0 < x1 ? x1 : x0) + halfw + 1.0f;
    miny = (y0 < y1 ? y0 : y1) - halfw - 1.0f;
    maxy = (y0 < y1 ? y1 : y0) + halfw + 1.0f;
    xa = (int)floorf(minx);
    xb = (int)ceilf(maxx);
    ya = (int)floorf(miny);
    yb = (int)ceilf(maxy);
    if (xa < 0) xa = 0;
    if (ya < 0) ya = 0;
    if (xb > c->w - 1) xb = c->w - 1;
    if (yb > c->h - 1) yb = c->h - 1;

    dx = x1 - x0;
    dy = y1 - y0;
    lensq = dx * dx + dy * dy;
    for (py = ya; py <= yb; py++) {
        float cy = py + 0.5f;
        for (px = xa; px <= xb; px++) {
            float cx = px + 0.5f;
            float t = lensq > 0.0f
                ? ((cx - x0) * dx + (cy - y0) * dy) / lensq : 0.0f;
            float ddx, ddy, d, cov;
            if (t < 0.0f) t = 0.0f;
            if (t > 1.0f) t = 1.0f;
            ddx = cx - (x0 + t * dx);
            ddy = cy - (y0 + t * dy);
            d = sqrtf(ddx * ddx + ddy * ddy);
            cov = halfw + 0.5f - d;
            if (cov <= 0.0f)
                continue;
            if (cov > 1.0f)
                cov = 1.0f;
            pnr_blend_px(c, px, py, rgb, (int)(cov * 255.0f + 0.5f));
        }
    }
}

/* Line stroke with the context's current pen width. */
static inline void pnr_stroke(pnr_ctx *c, float x0, float y0,
                              float x1, float y1)
{
    pnr_stroke_h(c, x0, y0, x1, y1, c->lw_px * 0.5f);
}

/* Round dot of at least one pixel diameter (device coordinates). */
static inline void pnr_dot(pnr_ctx *c, float x, float y)
{
    float halfw = c->lw_px * 0.5f;
    if (halfw < 0.5f)
        halfw = 0.5f;
    pnr_stroke_h(c, x, y, x, y, halfw);
}

/* Exact rectangle fill (integer scanline rects stay crisp). */
static inline void pnr_fill_rect(pnr_ctx *c, float fx1, float fy1,
                                 float fx2, float fy2)
{
    int x1 = (int)fx1, y1 = (int)fy1, x2 = (int)fx2, y2 = (int)fy2;
    const unsigned char *rgb;
    int erase, x, y, t;

    if (c->px == NULL)
        return;
    if (x2 < x1) { t = x1; x1 = x2; x2 = t; }
    if (y2 < y1) { t = y1; y1 = y2; y2 = t; }
    if (x1 < 0) x1 = 0;
    if (y1 < 0) y1 = 0;
    if (x2 > c->w - 1) x2 = c->w - 1;
    if (y2 > c->h - 1) y2 = c->h - 1;
    if (x1 > x2 || y1 > y2)
        return;
    rgb = pnr_ink(c, c->cindex);
    erase = (c->trans && c->cindex == 0);
    for (y = y1; y <= y2; y++)
        for (x = x1; x <= x2; x++)
            pnr_blend_px(c, x, y, erase ? NULL : rgb, 255);
}

/* Overwrite one pixel (image rows): opaque color, or transparent for
 * index 0 on a transparent context.  Pixel-index coordinates. */
static inline void pnr_put_pixel(pnr_ctx *c, int x, int y, int idx)
{
    unsigned char *p;
    if (c->px == NULL || x < 0 || x >= c->w || y < 0 || y >= c->h)
        return;
    if (idx < 0 || idx >= PNR_NC)
        idx = 1;
    p = &c->px[(y * c->w + x) * 4];
    if (c->trans && idx == 0) {
        p[0] = p[1] = p[2] = p[3] = 0;
        return;
    }
    p[0] = c->ctable[idx * 3 + 0];
    p[1] = c->ctable[idx * 3 + 1];
    p[2] = c->ctable[idx * 3 + 2];
    p[3] = 255;
}

/* Filled polygon: per pixel row, 8 sub-scanlines in float precision;
 * a pixel's coverage is the accumulated exact inside-span overlap
 * along x.  Even-odd pairing, matching GRFA's software scan. */
static inline void pnr_fill_polygon(pnr_ctx *c, int n,
                                    const float *px, const float *py)
{
    const unsigned char *rgb;
    float *xs;
    float minx, maxx, miny, maxy;
    int erase, row, i, k, xa, xb, ya, yb;

    if (c->px == NULL || n < 3)
        return;
    xs = malloc(sizeof(float) * (size_t)n);
    if (xs == NULL)
        return;
    erase = (c->trans && c->cindex == 0);
    rgb = erase ? NULL : &c->ctable[c->cindex * 3];

    minx = maxx = px[0];
    miny = maxy = py[0];
    for (i = 1; i < n; i++) {
        if (px[i] < minx) minx = px[i];
        if (px[i] > maxx) maxx = px[i];
        if (py[i] < miny) miny = py[i];
        if (py[i] > maxy) maxy = py[i];
    }
    xa = (int)floorf(minx) - 1;
    xb = (int)ceilf(maxx) + 1;
    ya = (int)floorf(miny) - 1;
    yb = (int)ceilf(maxy) + 1;
    if (xa < 0) xa = 0;
    if (ya < 0) ya = 0;
    if (xb > c->w - 1) xb = c->w - 1;
    if (yb > c->h - 1) yb = c->h - 1;
    {
        int *acc = calloc(sizeof(int), (size_t)(xb - xa + 1));
        if (acc == NULL) {
            free(xs);
            return;
        }
        for (row = ya; row <= yb; row++) {
            int sub, xx;
            memset(acc, 0, sizeof(int) * (size_t)(xb - xa + 1));
            for (sub = 0; sub < PNR_FILL_SUB; sub++) {
                float ys = row + (sub + 0.5f) / (float)PNR_FILL_SUB;
                int nc = 0;
                for (i = 0; i < n; i++) {
                    int j = (i + 1) % n;
                    float y0 = py[i], y1 = py[j];
                    if ((y0 <= ys && ys < y1) || (y1 <= ys && ys < y0)) {
                        float t = (ys - y0) / (y1 - y0);
                        xs[nc++] = px[i] + t * (px[j] - px[i]);
                        if (nc > n)
                            break;
                    }
                }
                for (i = 1; i < nc; i++) {
                    float v = xs[i];
                    for (k = i - 1; k >= 0 && xs[k] > v; k--)
                        xs[k + 1] = xs[k];
                    xs[k + 1] = v;
                }
                for (i = 0; i + 1 < nc; i += 2) {
                    float a = xs[i], b = xs[i + 1];
                    int c0, c1;
                    if (b < (float)xa || a > (float)(xb + 1))
                        continue;
                    c0 = a > (float)xa ? (int)floorf(a) : xa;
                    c1 = b < (float)(xb + 1) ? (int)ceilf(b) : xb + 1;
                    for (xx = c0; xx < c1; xx++) {
                        float lo = a > (float)xx ? a : (float)xx;
                        float hi = b < (float)(xx + 1) ? b
                                                       : (float)(xx + 1);
                        float ov = hi - lo;
                        if (ov > 0.0f)
                            acc[xx - xa] +=
                                (int)(ov * 255.0f / PNR_FILL_SUB + 0.5f);
                    }
                }
            }
            for (xx = xa; xx <= xb; xx++) {
                int cv = acc[xx - xa];
                if (cv > 0)
                    pnr_blend_px(c, xx, row, rgb, cv > 255 ? 255 : cv);
            }
        }
        free(acc);
    }
    free(xs);
}

#endif /* PGPLOT_RASTER_AA_H */
