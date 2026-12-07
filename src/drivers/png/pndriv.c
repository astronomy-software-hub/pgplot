/* pndriv.c -- PGPLOT PNG driver (port of drivers/pndriv.c).
 *
 * Supports /PNG (opaque background) and /TPNG (transparent background)
 * via the MODE parameter. Default file name: pgplot.png. Default
 * dimensions: 1700x1360 logical pixels (env PGPLOT_PNG_WIDTH/HEIGHT).
 * Multiple concurrent devices supported; each page after the first
 * goes to filename_N.
 *
 * Resolution model: the reported dpi scales with the requested width
 * (dpi = 170 * width/1700), so the plot's physical width stays 10
 * inches whatever the pixel dimensions -- the defaults are the
 * original 850x680@85dpi layout with twice the pixels.
 *
 * Rendering (default): an analytic-coverage anti-aliasing engine, in
 * the spirit of rasterizers like Agg.  The device keeps a
 * premultiplied RGBA buffer at the logical size and rasterizes every
 * primitive with per-pixel coverage: a stroke is the exact segment
 * swept by the current line width, with alpha = clamp(halfwidth + 0.5
 * - distance, 0, 1) per pixel (256 coverage levels, sub-pixel widths
 * supported).  The driver advertises native thick lines (capability
 * 'T', opcode 22) so it receives real widths instead of parallel
 * strokes.  /PNG output is 8-bit RGB; /TPNG output is RGBA with alpha
 * from ink coverage (index 0 is the background: painting it erases).
 *
 * Native text: when built against FreeType the engine also advertises
 * outline text (capability 'T' at position 12, opcode 31) and
 * rasterizes glyph bitmaps from system TrueType fonts -- DejaVu by
 * default (fc-match, with static path fallbacks; PGPLOT_PNG_TTF
 * overrides the file for all four PGPLOT fonts).  Glyphs outside the
 * plain-ASCII native contract (PGPLOT escape markup, greek symbols)
 * keep their Hershey strokes; if FreeType is absent at build time or
 * no font is found at run time, all text falls back to Hershey
 * strokes automatically.
 *
 * Legacy mode: PGPLOT_PNG_AA=0 or 1 restores the original 8-bit
 * indexed-palette renderer byte-for-byte (no anti-aliasing, Hershey
 * strokes, thick lines as parallel strokes).
 */
/* popen/pclose are POSIX, hidden by glibc under strict -std=c11. */
#define _POSIX_C_SOURCE 200809L

#include "pgprot.h"
#include "pgstr.h"
#include "pgplot/driver.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <png.h>

#ifdef PN_HAVE_FREETYPE
#include <ft2build.h>
#include FT_FREETYPE_H
#endif

#define PN_TRANS_OFF 1
#define PN_TRANS_ON  2
#define PN_DEFAULT_WIDTH  1700
#define PN_DEFAULT_HEIGHT 1360
#define PN_BASE_WIDTH  1700     /* width at which the base dpi applies */
#define PN_BASE_DPI    170.0f   /* logical dpi at PN_BASE_WIDTH */
#define PN_NCOLORS 256
#define PN_CAPABILITIES_AA      "HNNATRPNYNNT"
#define PN_CAPABILITIES_LEGACY  "HNNNNRPNYN"
#define PN_DEFAULT_FILENAME "pgplot.png"
#define PN_IDENT_BASIC  "PGPLOT /png"
#define PN_IDENT_TRANS  "PGPLOT /tpng"
#define PN_NAME_BASIC   "PNG (Portable Network Graphics file)"
#define PN_NAME_TRANS   "TPNG (Portable Network Graphics file - transparent background)"

typedef unsigned char pn_color_comp;
typedef unsigned char pn_color_idx;

static const pn_color_comp pn_base_colors[] = {
      0,   0,   0,  255, 255, 255,  255,   0,   0,    0, 255,   0,
      0,   0, 255,    0, 255, 255,  255,   0, 255,  255, 255,   0,
    255, 128,   0,  128, 255,   0,    0, 255, 128,    0, 128, 255,
    128,   0, 255,  255,   0, 128,   85,  85,  85,  170, 170, 170
};

typedef struct pn_device {
    int w, h;
    long npix;
    int trans, error;
    int aa;                 /* 1 = analytic RGBA engine, 0 = legacy */
    int lw_units;           /* PGPLOT line width (units of 0.005 in) */
    float lw_px;            /* current line width in device pixels */
    unsigned char *rgba;    /* premultiplied RGBA, aa mode */
    pn_color_idx *pixmap;   /* color indices, legacy mode */
    int npages;
    char *filename;
    pn_color_comp ctable[PN_NCOLORS * 3];
    pn_color_idx cindex;
    int devnum;
    int pn_npts;            /* polygon fill: vertices expected/received */
    int pn_ptgot;           /* polygon fill: vertices received so far */
    float *pn_vx, *pn_vy;   /* polygon fill: accumulated vertices */
} pn_device;

static pn_device **pn_devices;
static int pn_nallocated;
static int pn_active;
static int pn_firsttime = 1;
static pn_color_comp pn_default_ctable[PN_NCOLORS * 3];
static int pn_default_aa;

#define PN_DEV (pn_devices[pn_active])

#define PN_ALLOC_INC 128

static const char *pn_ident(void)
{
    return "PGPLOT /png";
}

static void pn_init_default_ctable(void)
{
    static const pn_color_comp half[3] = { 128, 128, 128 };
    int i;
    memcpy(pn_default_ctable, pn_base_colors, 3 * 16);
    for (i = 16; i < PN_NCOLORS; i++)
        memcpy(pn_default_ctable + i * 3, half, 3);
}

static void pn_init_all(void)
{
    const char *s = getenv("PGPLOT_PNG_AA");
    pn_devices = NULL;
    pn_nallocated = 0;
    pn_active = -1;
    pn_default_aa = 1;
    if (s != NULL && atoi(s) <= 1)
        pn_default_aa = 0;
}

/* Logical surface size from the environment.  NOTE: the original had
 * a bug: width_string = "DEFAULT_WIDTH" (a string literal) instead of
 * the numeric default. Our port fixes that. */
static void pn_env_size(int *w, int *h)
{
    const char *ws = getenv("PGPLOT_PNG_WIDTH");
    const char *hs = getenv("PGPLOT_PNG_HEIGHT");
    *w = PN_DEFAULT_WIDTH;
    *h = PN_DEFAULT_HEIGHT;
    if (ws) {
        int v = atoi(ws);
        if (v > 0) *w = v;
    }
    if (hs) {
        int v = atoi(hs);
        if (v > 0) *h = v;
    }
}

static void pn_set_crep(pn_device *dev, int idx, pn_color_comp r,
                        pn_color_comp g, pn_color_comp b)
{
    dev->ctable[idx * 3 + 0] = r;
    dev->ctable[idx * 3 + 1] = g;
    dev->ctable[idx * 3 + 2] = b;
}

static void pn_get_crep(pn_device *dev, int idx, pn_color_comp *r,
                        pn_color_comp *g, pn_color_comp *b)
{
    *r = dev->ctable[idx * 3 + 0];
    *g = dev->ctable[idx * 3 + 1];
    *b = dev->ctable[idx * 3 + 2];
}

static void pn_swap(int *a, int *b) { int t = *a; *a = *b; *b = t; }

static float pn_dpi(const pn_device *dev)
{
    return PN_BASE_DPI * (float)dev->w / (float)PN_BASE_WIDTH;
}

static void pn_update_lw(pn_device *dev)
{
    int units = dev->lw_units > 0 ? dev->lw_units : 1;
    dev->lw_px = 0.005f * pn_dpi(dev) * (float)units;
}

/* ---- analytic-coverage engine ---- */

/* src-over blend of fully opaque ink with the given coverage; rgb ==
 * NULL erases (index 0 on /TPNG: premultiplied fade to transparent). */
static void pn_blend(pn_device *dev, int x, int y,
                     const pn_color_comp *rgb, int cov)
{
    unsigned char *p = &dev->rgba[(y * dev->w + x) * 4];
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

/* Rasterize a stroke as the band swept by a pen of the given
 * half-width along the segment: per-pixel coverage is the distance to
 * the segment ramped over one pixel (clamp(halfw + 0.5 - d, 0, 1)),
 * which yields sub-pixel-accurate, 256-level anti-aliasing.  A
 * zero-length segment becomes a round dot. */
static void pn_stroke(pn_device *dev, float x0, float y0,
                      float x1, float y1, float halfw, pn_color_idx idx)
{
    const pn_color_comp *rgb;
    float minx, miny, maxx, maxy, dx, dy, lensq;
    int xa, xb, ya, yb, px, py;

    if (dev->error || halfw <= 0.0f)
        return;
    rgb = (dev->trans && idx == 0) ? NULL : &dev->ctable[idx * 3];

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
    if (xb > dev->w - 1) xb = dev->w - 1;
    if (yb > dev->h - 1) yb = dev->h - 1;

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
            pn_blend(dev, px, py, rgb, (int)(cov * 255.0f + 0.5f));
        }
    }
}

/* Exact-coverage rectangle fill (integer-aligned scanline rects from
 * the polygon pipeline are rendered crisply). */
static void pn_fill_rect_aa(pn_device *dev, int x1, int y1,
                            int x2, int y2, pn_color_idx idx)
{
    const pn_color_comp *rgb;
    int erase, x, y;

    if (dev->error) return;
    if (x2 < x1 && y2 < y1) { pn_swap(&x1, &x2); pn_swap(&y1, &y2); }
    else if (y2 < y1) pn_swap(&y1, &y2);
    else if (x2 < x1) pn_swap(&x1, &x2);
    if (x1 < 0) x1 = 0;
    if (x2 >= dev->w) x2 = dev->w - 1;
    if (y1 < 0) y1 = 0;
    if (y2 >= dev->h) y2 = dev->h - 1;
    if (x1 > x2 || y1 > y2)
        return;

    erase = (dev->trans && idx == 0);
    rgb = &dev->ctable[idx * 3];
    for (y = y1; y <= y2; y++)
        for (x = x1; x <= x2; x++)
            pn_blend(dev, x, y, erase ? NULL : rgb, 255);
}

/* Overwrite one pixel (image rows): opaque color, or transparent for
 * index 0 on /TPNG. */
static void pn_put_pixel_aa(pn_device *dev, int x, int y, pn_color_idx idx)
{
    unsigned char *p;
    if (x < 0 || x >= dev->w || y < 0 || y >= dev->h)
        return;
    p = &dev->rgba[(y * dev->w + x) * 4];
    if (dev->trans && idx == 0) {
        p[0] = p[1] = p[2] = p[3] = 0;
        return;
    }
    p[0] = dev->ctable[idx * 3 + 0];
    p[1] = dev->ctable[idx * 3 + 1];
    p[2] = dev->ctable[idx * 3 + 2];
    p[3] = 255;
}

/* ---- legacy indexed renderer (PGPLOT_PNG_AA=0/1) ---- */

static void pn_set_pixel(pn_device *dev, int x, int y, pn_color_idx idx)
{
    if (x < 0 || x >= dev->w || y < 0 || y >= dev->h)
        return;
    dev->pixmap[y * dev->w + x] = idx;
}

static void pn_fill_rect(pn_device *dev, int x1, int y1, int x2, int y2,
                         pn_color_idx idx)
{
    int y;
    if (dev->error) return;
    if (x2 < x1 && y2 < y1) { pn_swap(&x1, &x2); pn_swap(&y1, &y2); }
    else if (y2 < y1) pn_swap(&y1, &y2);
    else if (x2 < x1) pn_swap(&x1, &x2);
    /* Clamp to the pixmap. */
    if (x1 < 0) x1 = 0;
    if (x2 >= dev->w) x2 = dev->w - 1;
    if (y1 < 0) y1 = 0;
    if (y2 >= dev->h) y2 = dev->h - 1;
    if (x1 > x2 || y1 > y2)
        return;
    for (y = y1; y <= y2; y++)
        memset(&dev->pixmap[y * dev->w + x1], idx,
               (size_t)(x2 - x1 + 1));
}

static void pn_draw_line(pn_device *dev, int x1, int y1, int x2, int y2,
                         pn_color_idx idx)
{
    int x, y;
    float rate;
    if (dev->error) return;
    if (x1 == x2 || y1 == y2) {
        pn_fill_rect(dev, x1, y1, x2, y2, idx);
        return;
    }
    if (abs(y2 - y1) > abs(x2 - x1)) {
        if (y1 > y2) { pn_swap(&x1, &x2); pn_swap(&y1, &y2); }
        rate = (x2 - x1) / (float)(y2 - y1);
        for (y = y1; y < y2; y++) {
            x = x1 + (int)((y - y1) * rate);
            pn_set_pixel(dev, x, y, idx);
        }
    } else {
        if (x1 > x2) { pn_swap(&x1, &x2); pn_swap(&y1, &y2); }
        rate = (y2 - y1) / (float)(x2 - x1);
        for (x = x1; x < x2; x++) {
            y = y1 + (int)((x - x1) * rate);
            pn_set_pixel(dev, x, y, idx);
        }
    }
}

#ifdef PN_HAVE_FREETYPE
/* ---- native (outline) text: FreeType glyph rasterization ----
 * grtext sends opcode 31 once per plain-ASCII glyph when the
 * capability string advertises 'T' at position 12.  rbuf holds
 * (x, y, orient deg, cap height px, font 1..4, code, mode); mode 0
 * draws the glyph with the current color and returns the advance in
 * rbuf[0]; non-zero mode asks for metrics (advance, ascender,
 * descender).  Any failure reports nbuf = 0 and grtext falls back to
 * Hershey strokes for that glyph. */

static FT_Library pn_ftlib;
static FT_Face pn_ftface[5];
static int pn_ftlib_state = -1;     /* -1 untried, 0 failed, 1 ready */
static int pn_ftface_tried[5];
static float pn_ftcap64[5];         /* measured cap height at 64 px */
static int pn_ftsize_face = -1;
static int pn_ftsize_px = -1;
static char pn_ftpath[5][512];
static int pn_ftpath_tried[5];

static int pn_ft_ready(void)
{
    if (pn_ftlib_state < 0)
        pn_ftlib_state = (FT_Init_FreeType(&pn_ftlib) == 0);
    return pn_ftlib_state == 1;
}

static int pn_ft_file_exists(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (f == NULL) return 0;
    fclose(f);
    return 1;
}

/* Locate a font file for a PGPLOT font.  PGPLOT_PNG_TTF overrides
 * everything (one file serves all four fonts); otherwise fc-match,
 * then the common DejaVu install paths.  Mapping: 1 simplex roman ->
 * serif, 2 roman duplex -> serif bold, 3 italic -> serif italic,
 * 4 gothic english -> sans. */
static const char *pn_ft_font_file(int fi)
{
    static const char *const fcquery[5] = {
        NULL, "DejaVu Serif", "DejaVu Serif:bold",
        "DejaVu Serif:italic", "DejaVu Sans"
    };
    static const char *const fallback[5][3] = {
        { NULL, NULL, NULL },
        { "/usr/share/fonts/truetype/dejavu/DejaVuSerif.ttf",
          "/usr/share/fonts/dejavu/DejaVuSerif.ttf", NULL },
        { "/usr/share/fonts/truetype/dejavu/DejaVuSerif-Bold.ttf",
          "/usr/share/fonts/dejavu/DejaVuSerif-Bold.ttf", NULL },
        { "/usr/share/fonts/truetype/dejavu/DejaVuSerif-Italic.ttf",
          "/usr/share/fonts/dejavu/DejaVuSerif-Italic.ttf", NULL },
        { "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
          "/usr/share/fonts/dejavu/DejaVuSans.ttf", NULL },
    };
    const char *env = getenv("PGPLOT_PNG_TTF");
    int i;

    if (fi < 1 || fi > 4)
        return NULL;
    if (pn_ftpath_tried[fi])
        return pn_ftpath[fi][0] ? pn_ftpath[fi] : NULL;
    pn_ftpath_tried[fi] = 1;

    if (env && *env && pn_ft_file_exists(env)) {
        snprintf(pn_ftpath[fi], sizeof pn_ftpath[fi], "%s", env);
        return pn_ftpath[fi];
    }
    if (fcquery[fi] != NULL) {
        char cmd[600];
        FILE *p;
        snprintf(cmd, sizeof cmd,
                 "fc-match -f '%%{file}' '%s' 2>/dev/null", fcquery[fi]);
        p = popen(cmd, "r");
        if (p != NULL) {
            if (fgets(pn_ftpath[fi], sizeof pn_ftpath[fi], p) != NULL) {
                size_t l = strlen(pn_ftpath[fi]);
                while (l > 0 && (pn_ftpath[fi][l - 1] == '\n' ||
                                 pn_ftpath[fi][l - 1] == '\r'))
                    pn_ftpath[fi][--l] = '\0';
                if (l == 0 || !pn_ft_file_exists(pn_ftpath[fi]))
                    pn_ftpath[fi][0] = '\0';
            } else {
                pn_ftpath[fi][0] = '\0';
            }
            pclose(p);
        }
        if (pn_ftpath[fi][0])
            return pn_ftpath[fi];
    }
    for (i = 0; fallback[fi][i] != NULL; i++) {
        if (pn_ft_file_exists(fallback[fi][i])) {
            snprintf(pn_ftpath[fi], sizeof pn_ftpath[fi], "%s",
                     fallback[fi][i]);
            return pn_ftpath[fi];
        }
    }
    return NULL;
}

static FT_Face pn_ft_face(int fi)
{
    const char *path;
    if (fi < 1 || fi > 4 || !pn_ft_ready())
        return NULL;
    if (!pn_ftface_tried[fi]) {
        pn_ftface_tried[fi] = 1;
        path = pn_ft_font_file(fi);
        if (path != NULL && FT_New_Face(pn_ftlib, path, 0,
                                        &pn_ftface[fi]) == 0) {
            /* Measure the cap height ('H') at 64 px for sizing. */
            if (FT_Set_Pixel_Sizes(pn_ftface[fi], 0, 64) == 0 &&
                FT_Load_Char(pn_ftface[fi], 'H', FT_LOAD_NO_BITMAP) == 0) {
                pn_ftcap64[fi] =
                    (float)pn_ftface[fi]->glyph->metrics.height / 64.0f;
            }
            pn_ftsize_face = -1;
        } else {
            pn_ftface[fi] = NULL;
        }
    }
    return pn_ftface[fi];
}

static int pn_ft_set_size(FT_Face face, int fi, int px)
{
    if (pn_ftsize_face == fi && pn_ftsize_px == px)
        return 0;
    if (FT_Set_Pixel_Sizes(face, 0, (FT_UInt)px) != 0)
        return -1;
    pn_ftsize_face = fi;
    pn_ftsize_px = px;
    return 0;
}

static void pn_ft_blend(pn_device *dev, FT_GlyphSlot slot,
                        int ox, int oy, const unsigned char *rgb)
{
    FT_Bitmap *bm = &slot->bitmap;
    int r, c;

    if (bm->pixel_mode != FT_PIXEL_MODE_GRAY || bm->buffer == NULL)
        return;
    for (r = 0; r < (int)bm->rows; r++) {
        int y = oy - r;
        const unsigned char *line;
        if (y < 0 || y >= dev->h)
            continue;
        line = bm->buffer + (size_t)r * (size_t)bm->pitch;
        for (c = 0; c < (int)bm->width; c++) {
            int x = ox + c;
            if (x < 0 || x >= dev->w || line[c] == 0)
                continue;
            pn_blend(dev, x, y, rgb, line[c]);
        }
    }
}
#endif /* PN_HAVE_FREETYPE */

/* Filled polygon with analytic horizontal coverage and 8-level
 * vertical supersampling: per pixel row the crossings are evaluated at
 * 8 sub-scanlines (float precision), each pixel's coverage is the mean
 * of the exact inside-span overlap along x.  Even-odd rule via sorted
 * crossing pairs, matching GRFA's software scan. */
#define PN_FILL_SUB 8
static void pn_fill_polygon_aa(pn_device *dev, int n,
                               const float *px, const float *py,
                               pn_color_idx idx)
{
    const pn_color_comp *rgb;
    float *xs;
    float minx, maxx, miny, maxy;
    int erase, row, i, k, xa, xb, ya, yb;

    if (dev->error || n < 3)
        return;
    xs = malloc(sizeof(float) * (size_t)n);
    if (!xs)
        return;
    erase = (dev->trans && idx == 0);
    rgb = erase ? NULL : &dev->ctable[idx * 3];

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
    if (xb > dev->w - 1) xb = dev->w - 1;
    if (yb > dev->h - 1) yb = dev->h - 1;

    /* Per-row accumulation with a small coverage accumulator. */
    {
        int *acc = calloc(sizeof(int), (size_t)(xb - xa + 1));
        if (!acc) {
            free(xs);
            return;
        }
        for (row = ya; row <= yb; row++) {
            int sub, xx;
            memset(acc, 0, (size_t)(xb - xa + 1));
            for (sub = 0; sub < PN_FILL_SUB; sub++) {
                float ys = row + (sub + 0.5f) / (float)PN_FILL_SUB;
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
                /* sort crossings (insertion sort; polygons are small) */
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
                        float hi = b < (float)(xx + 1) ? b : (float)(xx + 1);
                        float ov = hi - lo;
                        if (ov > 0.0f)
                            acc[xx - xa] +=
                                (int)(ov * 255.0f / PN_FILL_SUB + 0.5f);
                    }
                }
            }
            for (xx = xa; xx <= xb; xx++) {
                int cv = acc[xx - xa];
                if (cv > 0)
                    pn_blend(dev, xx, row, rgb, cv > 255 ? 255 : cv);
            }
        }
        free(acc);
    }
    free(xs);
}

static void pn_start_plot(pn_device *dev, int w, int h)
{
    dev->w = w;
    dev->h = h;
    dev->npix = dev->w * dev->h;
    if (dev->aa) {
        unsigned char *row;
        int rowbytes = dev->w * 4;
        int x, y;
        dev->rgba = malloc((size_t)dev->npix * 4);
        if (!dev->rgba) {
            fprintf(stderr, "%s: out of memory\n", pn_ident());
            dev->error = 1;
            return;
        }
        /* Background: opaque color 0, or fully transparent (/TPNG). */
        if (dev->trans) {
            memset(dev->rgba, 0, (size_t)dev->npix * 4);
        } else {
            row = malloc((size_t)rowbytes);
            if (!row) {
                fprintf(stderr, "%s: out of memory\n", pn_ident());
                dev->error = 1;
                return;
            }
            for (x = 0; x < dev->w; x++) {
                row[x * 4 + 0] = dev->ctable[0];
                row[x * 4 + 1] = dev->ctable[1];
                row[x * 4 + 2] = dev->ctable[2];
                row[x * 4 + 3] = 255;
            }
            for (y = 0; y < dev->h; y++)
                memcpy(dev->rgba + (size_t)y * rowbytes, row,
                       (size_t)rowbytes);
            free(row);
        }
    } else {
        dev->pixmap = malloc(dev->npix);
        if (!dev->pixmap) {
            fprintf(stderr, "%s: out of memory\n", pn_ident());
            dev->error = 1;
            return;
        }
        pn_fill_rect(dev, 0, 0, dev->w - 1, dev->h - 1, 0);
    }
    pn_update_lw(dev);
    dev->npages++;
}

static void pn_write_file(pn_device *dev);

static void pn_end_plot(pn_device *dev)
{
    if (dev->error) return;
    pn_write_file(dev);
    free(dev->rgba);
    free(dev->pixmap);
    dev->rgba = NULL;
    dev->pixmap = NULL;
}

static void pn_write_file(pn_device *dev)
{
    int i;
    char *filename;
    FILE *fp;
    png_structp png_ptr;
    png_infop info_ptr;
    png_color colors[PN_NCOLORS];
    pn_color_comp r, g, b;
    const int extra = 16;

    if (dev->error) return;
    for (i = 0; i < PN_NCOLORS; i++) {
        pn_get_crep(dev, i, &r, &g, &b);
        colors[i].red = r;
        colors[i].green = g;
        colors[i].blue = b;
    }
    filename = malloc(strlen(dev->filename) + extra + 1);
    if (!filename) { dev->error = 1; return; }
    strcpy(filename, dev->filename);
    if (strcmp("-", filename) != 0 && dev->npages > 1)
        sprintf(filename, "%s_%d", dev->filename, dev->npages);

    if (strcmp("-", filename) != 0) {
        if (!(fp = fopen(filename, "wb"))) {
            dev->error = 1;
            free(filename);
            return;
        }
    } else {
        fp = stdout;
    }

    png_ptr = png_create_write_struct(PNG_LIBPNG_VER_STRING, NULL, NULL, NULL);
    info_ptr = png_create_info_struct(png_ptr);
    if (!info_ptr || setjmp(png_jmpbuf(png_ptr))) {
        png_destroy_write_struct(&png_ptr, info_ptr ? &info_ptr : NULL);
        dev->error = 1;
        if (fp != stdout) fclose(fp);
        free(filename);
        return;
    }
    png_init_io(png_ptr, fp);
    {
        png_text text[1];
        text[0].key = "Software";
        text[0].text = "PGPLOT Graphics Subroutine Library";
        text[0].text_length = strlen(text[0].text);
        text[0].compression = PNG_TEXT_COMPRESSION_NONE;
        png_set_text(png_ptr, info_ptr, text, 1);
    }
    if (!dev->aa) {
        png_set_IHDR(png_ptr, info_ptr, dev->w, dev->h, 8,
                     PNG_COLOR_TYPE_PALETTE, PNG_INTERLACE_NONE,
                     PNG_COMPRESSION_TYPE_DEFAULT, PNG_FILTER_TYPE_DEFAULT);
        png_set_PLTE(png_ptr, info_ptr, colors, PN_NCOLORS);
        if (dev->trans) {
            png_byte bg_idx = 0;
            png_set_tRNS(png_ptr, info_ptr, &bg_idx, 1, NULL);
        }
        png_write_info(png_ptr, info_ptr);
        for (i = dev->h - 1; i >= 0; i--)
            png_write_row(png_ptr, &dev->pixmap[i * dev->w]);
    } else {
        unsigned char *row = malloc((size_t)dev->w * 4);
        int x, y;
        if (!row) {
            png_destroy_write_struct(&png_ptr, &info_ptr);
            dev->error = 1;
            if (fp != stdout) fclose(fp);
            free(filename);
            return;
        }
        png_set_IHDR(png_ptr, info_ptr, dev->w, dev->h, 8,
                     dev->trans ? PNG_COLOR_TYPE_RGBA : PNG_COLOR_TYPE_RGB,
                     PNG_INTERLACE_NONE,
                     PNG_COMPRESSION_TYPE_DEFAULT, PNG_FILTER_TYPE_DEFAULT);
        png_write_info(png_ptr, info_ptr);
        for (y = dev->h - 1; y >= 0; y--) {
            const unsigned char *src = &dev->rgba[(size_t)y * dev->w * 4];
            unsigned char *p = row;
            for (x = 0; x < dev->w; x++) {
                if (dev->trans) {
                    /* PNG stores straight (non-premultiplied) alpha. */
                    unsigned a = src[3];
                    if (a == 0) {
                        *p++ = 0; *p++ = 0; *p++ = 0; *p++ = 0;
                    } else {
                        *p++ = (unsigned char)((src[0] * 255u + a / 2) / a);
                        *p++ = (unsigned char)((src[1] * 255u + a / 2) / a);
                        *p++ = (unsigned char)((src[2] * 255u + a / 2) / a);
                        *p++ = (unsigned char)a;
                    }
                } else {
                    *p++ = src[0];
                    *p++ = src[1];
                    *p++ = src[2];
                }
                src += 4;
            }
            png_write_row(png_ptr, row);
        }
        free(row);
    }
    png_write_end(png_ptr, info_ptr);
    png_destroy_write_struct(&png_ptr, &info_ptr);
    if (fp != stdout) fclose(fp);
    free(filename);
}

void pndriv_(const int *ifunc, float *rbuf, int *nbuf, char *chr,
             int *lchr, int chr_cap, const int *mode)
{
    int i;
    const char *name;
    pn_device *dev;

    if (pn_firsttime) {
        pn_init_default_ctable();
        pn_init_all();
        pn_firsttime = 0;
    }

    switch (*ifunc) {
    case 1: /* Device name */
        if (*mode & PN_TRANS_ON)
            name = PN_NAME_TRANS;
        else
            name = PN_NAME_BASIC;
        pgstr_assign(chr, chr_cap, name, (int)strlen(name));
        *lchr = (int)strlen(name);
        return;

    case 2:
        rbuf[0] = 0; rbuf[1] = -1; rbuf[2] = 0; rbuf[3] = -1;
        rbuf[4] = 0; rbuf[5] = 255;
        *nbuf = 6;
        return;

    case 3: {
        /* Resolution: dpi scales with the requested width so the
         * physical width stays PN_BASE_WIDTH/PN_BASE_DPI inches. */
        int w, h;
        float dpi;
        pn_env_size(&w, &h);
        dpi = PN_BASE_DPI * ((float)w / (float)PN_BASE_WIDTH);
        rbuf[0] = dpi; rbuf[1] = dpi; rbuf[2] = 1.0f;
        *nbuf = 3;
        return;
    }

    case 4:
        name = pn_default_aa ? PN_CAPABILITIES_AA : PN_CAPABILITIES_LEGACY;
        pgstr_assign(chr, chr_cap, name, (int)strlen(name));
        *lchr = (int)strlen(name);
        return;

    case 5:
        pgstr_assign(chr, chr_cap, PN_DEFAULT_FILENAME,
                     (int)strlen(PN_DEFAULT_FILENAME));
        *lchr = (int)strlen(PN_DEFAULT_FILENAME);
        return;

    case 6: {
        int w, h;
        pn_env_size(&w, &h);
        rbuf[0] = 0.0f;
        rbuf[1] = (float)(w - 1);
        rbuf[2] = 0.0f;
        rbuf[3] = (float)(h - 1);
        *nbuf = 4;
        return;
    }

    case 7:
        rbuf[0] = 1.0f;
        *nbuf = 1;
        return;

    case 8:
        pn_active = (int)rbuf[1];
        return;

    case 9: { /* Open device */
        int devnum = -1;
        pn_device *dev;
        for (i = 0; i < pn_nallocated; i++) {
            if (pn_devices[i] == NULL) { devnum = i; break; }
        }
        if (devnum < 0)
            devnum = pn_nallocated;
        if (devnum >= pn_nallocated) {
            pn_device **tmp = realloc(pn_devices,
                sizeof(pn_device *) * (pn_nallocated + PN_ALLOC_INC));
            if (!tmp) return;
            pn_devices = tmp;
            for (i = pn_nallocated; i < pn_nallocated + PN_ALLOC_INC; i++)
                pn_devices[i] = NULL;
            pn_nallocated += PN_ALLOC_INC;
        }
        dev = calloc(1, sizeof(pn_device));
        if (!dev) return;
        pn_devices[devnum] = dev;
        dev->filename = malloc(*lchr + 1);
        if (!dev->filename) { free(dev); pn_devices[devnum] = NULL; return; }
        memcpy(dev->filename, chr, (size_t)*lchr);
        dev->filename[*lchr] = '\0';
        pn_active = devnum;
        memcpy(dev->ctable, pn_default_ctable, 3 * PN_NCOLORS);
        dev->devnum = devnum;
        dev->npages = 0;
        dev->error = 0;
        dev->rgba = NULL;
        dev->pixmap = NULL;
        dev->trans = (*mode & PN_TRANS_ON) ? 1 : 0;
        dev->aa = pn_default_aa;
        dev->lw_units = 1;
        dev->lw_px = 0.005f * PN_BASE_DPI;
        dev->pn_npts = 0;
        dev->pn_ptgot = 0;
        dev->pn_vx = NULL;
        dev->pn_vy = NULL;
        rbuf[0] = (float)devnum;
        rbuf[1] = 1.0f;
        *nbuf = 2;
        return;
    }

    case 10: { /* Close device */
        pn_device *dev = PN_DEV;
        int devnum = dev->devnum;
        free(dev->filename);
        free(dev->pn_vx);
        free(dev->pn_vy);
        free(dev);
        pn_devices[devnum] = NULL;
        if (pn_active == devnum)
            pn_active = -1;
        return;
    }

    case 11: /* Begin picture */
        pn_start_plot(PN_DEV, (int)rbuf[0] + 1, (int)rbuf[1] + 1);
        return;

    case 12: /* Draw line */
        dev = PN_DEV;
        if (dev->aa)
            pn_stroke(dev, rbuf[0] + 0.5f, rbuf[1] + 0.5f,
                      rbuf[2] + 0.5f, rbuf[3] + 0.5f,
                      dev->lw_px * 0.5f, dev->cindex);
        else
            pn_draw_line(dev, (int)rbuf[0], (int)rbuf[1],
                         (int)rbuf[2], (int)rbuf[3], dev->cindex);
        return;

    case 13: { /* Draw dot */
        float halfw;
        dev = PN_DEV;
        if (!dev->error && dev->aa) {
            halfw = dev->lw_px * 0.5f;
            if (halfw < 0.5f)
                halfw = 0.5f;
            pn_stroke(dev, rbuf[0] + 0.5f, rbuf[1] + 0.5f,
                      rbuf[0] + 0.5f, rbuf[1] + 0.5f, halfw, dev->cindex);
        } else if (!dev->error) {
            pn_set_pixel(dev, (int)rbuf[0], (int)rbuf[1], dev->cindex);
        }
        return;
    }

    case 14: /* End picture */
        pn_end_plot(PN_DEV);
        return;

    case 15: /* Set color index */
        PN_DEV->cindex = (pn_color_idx)rbuf[0];
        return;

    case 16: /* Flush */
    case 18: /* Erase alpha */
    case 23: /* Escape */
        return;

    case 20: { /* Polygon fill (capability 'A'); GRFA contract */
        dev = PN_DEV;
        if (!dev->aa)
            return;
        if (dev->pn_npts == 0) {
            int nv = (int)(rbuf[0] + 0.5f);
            if (nv < 3)
                return;
            {
                float *vx = realloc(dev->pn_vx, sizeof(float) * (size_t)nv);
                float *vy = realloc(dev->pn_vy, sizeof(float) * (size_t)nv);
                if (!vx || !vy) {
                    free(vx);
                    free(vy);
                    return;
                }
                dev->pn_vx = vx;
                dev->pn_vy = vy;
            }
            dev->pn_npts = nv;
            return;
        }
        dev->pn_vx[dev->pn_ptgot] = rbuf[0] + 0.5f;
        dev->pn_vy[dev->pn_ptgot] = rbuf[1] + 0.5f;
        dev->pn_ptgot++;
        if (dev->pn_ptgot >= dev->pn_npts) {
            pn_fill_polygon_aa(dev, dev->pn_npts,
                               dev->pn_vx, dev->pn_vy, dev->cindex);
            dev->pn_npts = 0;
            dev->pn_ptgot = 0;
        }
        return;
    }

    case 21: /* Set color representation */
        pn_set_crep(PN_DEV, (int)rbuf[0],
                    (pn_color_comp)(rbuf[1] * 255.0f),
                    (pn_color_comp)(rbuf[2] * 255.0f),
                    (pn_color_comp)(rbuf[3] * 255.0f));
        return;

    case 22: /* Set line width (native; capability 'T') */
        dev = PN_DEV;
        if (dev->aa) {
            int units = (int)(rbuf[0] + 0.5f);
            if (units < 1)
                units = 1;
            dev->lw_units = units;
            if (dev->w > 0)
                pn_update_lw(dev);
        }
        return;

    case 24: /* Rectangle fill */
        dev = PN_DEV;
        if (dev->aa)
            pn_fill_rect_aa(dev, (int)rbuf[0], (int)rbuf[1],
                            (int)rbuf[2], (int)rbuf[3], dev->cindex);
        else
            pn_fill_rect(dev, (int)rbuf[0], (int)rbuf[1],
                         (int)rbuf[2], (int)rbuf[3], dev->cindex);
        return;

    case 26: { /* Line of pixels */
        int x = (int)rbuf[0], y = (int)rbuf[1];
        dev = PN_DEV;
        for (i = 0; i < *nbuf - 2; i++) {
            if (dev->aa)
                pn_put_pixel_aa(dev, x + i, y, (pn_color_idx)rbuf[i + 2]);
            else
                pn_set_pixel(dev, x + i, y, (pn_color_idx)rbuf[i + 2]);
        }
        return;
    }

    case 29: { /* Query color representation */
        pn_color_comp r, g, b;
        pn_get_crep(PN_DEV, (int)rbuf[0], &r, &g, &b);
        rbuf[1] = r / 255.0f;
        rbuf[2] = g / 255.0f;
        rbuf[3] = b / 255.0f;
        *nbuf = 4;
        return;
    }

    case 31: { /* Native text: draw one glyph, return its advance. */
#ifdef PN_HAVE_FREETYPE
        int fi = nintf_(rbuf[4]);
        int code = nintf_(rbuf[5]);
        FT_Face face;
        int sizepx;
        float cap64;

        dev = PN_DEV;
        *nbuf = 0;
        if (!dev->aa || fi < 1 || fi > 4 || code < 32 || code > 126 ||
            rbuf[3] <= 0.0f)
            return;
        face = pn_ft_face(fi);
        if (face == NULL)
            return;
        cap64 = pn_ftcap64[fi] > 1.0f ? pn_ftcap64[fi] : 46.0f;
        sizepx = (int)(rbuf[3] * 64.0f / cap64 + 0.5f);
        if (sizepx < 4) sizepx = 4;
        if (sizepx > 1024) sizepx = 1024;
        if (pn_ft_set_size(face, fi, sizepx) != 0)
            return;
        if (rbuf[6] != 0.0f) {
            /* Metrics query: identity transform. */
            FT_Set_Transform(face, NULL, NULL);
            if (FT_Load_Char(face, code, FT_LOAD_NO_BITMAP) != 0)
                return;
            rbuf[0] = (float)(face->glyph->advance.x / 64.0);
            rbuf[1] = (float)(face->size->metrics.ascender / 64.0);
            rbuf[2] = (float)(-face->size->metrics.descender / 64.0);
            *nbuf = 1;
            return;
        }
        {
            FT_Matrix m;
            double rad = rbuf[2] * (double)(3.14159265359 / 180.0);
            m.xx = (FT_Fixed)(cos(rad) * 65536.0);
            m.xy = (FT_Fixed)(-sin(rad) * 65536.0);
            m.yx = (FT_Fixed)(sin(rad) * 65536.0);
            m.yy = (FT_Fixed)(cos(rad) * 65536.0);
            FT_Set_Transform(face, &m, NULL);
            if (FT_Load_Char(face, code, FT_LOAD_RENDER) != 0)
                return;
            pn_ft_blend(dev, face->glyph,
                        (int)floorf(rbuf[0] + 0.5f) +
                            face->glyph->bitmap_left,
                        (int)floorf(rbuf[1] + 0.5f) +
                            face->glyph->bitmap_top,
                        (dev->trans && dev->cindex == 0)
                            ? NULL
                            : &dev->ctable[dev->cindex * 3]);
            rbuf[0] = (float)(face->glyph->advance.x / 64.0);
            *nbuf = 1;
            return;
        }
#else
        (void)rbuf;
        (void)nbuf;
        *nbuf = 0;
#endif
        return;
    }

    default:
        fprintf(stderr, "%s: unhandled opcode = %d\n", pn_ident(), *ifunc);
        *nbuf = -1;
    }
}
