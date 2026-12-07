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
 * Anti-aliasing: the surface is rendered into a supersampled pixmap
 * (factor set by PGPLOT_PNG_AA, default 2, 0/1 disables, capped at 4)
 * and box-filtered down to the logical size at write time.  The device
 * simply declares the supersampled surface and dpi to GRPCKG, so line
 * widths, character sizes and markers scale automatically.  With AA
 * the output is 8-bit RGB (/PNG) or RGBA (/TPNG, alpha from ink
 * coverage); without AA the original indexed-palette format is kept.
 */
#include "pgprot.h"
#include "pgstr.h"
#include "pgplot/driver.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <png.h>

#define PN_TRANS_OFF 1
#define PN_TRANS_ON  2
#define PN_DEFAULT_WIDTH  1700
#define PN_DEFAULT_HEIGHT 1360
#define PN_BASE_WIDTH  1700     /* width at which the base dpi applies */
#define PN_BASE_DPI    170.0f   /* logical dpi at PN_BASE_WIDTH */
#define PN_NCOLORS 256
#define PN_CAPABILITIES "HNNNNRPNYN"
#define PN_DEFAULT_FILENAME "pgplot.png"
#define PN_IDENT_BASIC  "PGPLOT /png"
#define PN_IDENT_TRANS  "PGPLOT /tpng"
#define PN_NAME_BASIC   "PNG (Portable Network Graphics file)"
#define PN_NAME_TRANS   "TPNG (Portable Network Graphics file - transparent background)"
#define PN_MAX_SS 4

typedef unsigned char pn_color_comp;
typedef unsigned char pn_color_idx;

static const pn_color_comp pn_base_colors[] = {
      0,   0,   0,  255, 255, 255,  255,   0,   0,    0, 255,   0,
      0,   0, 255,    0, 255, 255,  255,   0, 255,  255, 255,   0,
    255, 128,   0,  128, 255,   0,    0, 255, 128,    0, 128, 255,
    128,   0, 255,  255,   0, 128,   85,  85,  85,  170, 170, 170
};

typedef struct pn_device {
    int w, h;          /* physical (supersampled) pixel dimensions */
    long npix;
    int trans, error;
    int ss;            /* supersample factor (1 = anti-aliasing off) */
    pn_color_idx *pixmap;
    int npages;
    char *filename;
    pn_color_comp ctable[PN_NCOLORS * 3];
    pn_color_idx cindex;
    int devnum;
} pn_device;

static pn_device **pn_devices;
static int pn_nallocated;
static int pn_active;
static int pn_firsttime = 1;
static pn_color_comp pn_default_ctable[PN_NCOLORS * 3];
static int pn_default_ss;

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

static void pn_init_all(void)
{
    const char *s = getenv("PGPLOT_PNG_AA");
    pn_devices = NULL;
    pn_nallocated = 0;
    pn_active = -1;
    pn_default_ss = 2;
    if (s != NULL) {
        int v = atoi(s);
        if (v <= 1)
            pn_default_ss = 1;
        else if (v > PN_MAX_SS)
            pn_default_ss = PN_MAX_SS;
        else
            pn_default_ss = v;
    }
}

/* Active device's supersample factor, or the default before any open. */
static int pn_ss(void)
{
    pn_device *dev = (pn_active >= 0) ? pn_devices[pn_active] : NULL;
    return dev ? dev->ss : pn_default_ss;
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

/* Bounds-checked pixel write (the original indexed the pixmap blindly,
 * which overruns the buffer when the image or wedge extends past the
 * device edge). */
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

static void pn_start_plot(pn_device *dev, int w, int h)
{
    dev->w = w;
    dev->h = h;
    dev->npix = dev->w * dev->h;
    dev->pixmap = malloc(dev->npix);
    if (!dev->pixmap) {
        fprintf(stderr, "%s: out of memory\n", pn_ident());
        dev->error = 1;
    }
    dev->npages++;
    pn_fill_rect(dev, 0, 0, dev->w - 1, dev->h - 1, 0);
}

static void pn_write_file(pn_device *dev);

static void pn_end_plot(pn_device *dev)
{
    if (dev->error) return;
    pn_write_file(dev);
    free(dev->pixmap);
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
    int aa = dev->ss > 1;
    int lw = dev->w / dev->ss, lh = dev->h / dev->ss;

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
    if (!aa) {
        png_set_IHDR(png_ptr, info_ptr, dev->w, dev->h, 8,
                     PNG_COLOR_TYPE_PALETTE, PNG_INTERLACE_NONE,
                     PNG_COMPRESSION_TYPE_DEFAULT, PNG_FILTER_TYPE_DEFAULT);
        png_set_PLTE(png_ptr, info_ptr, colors, PN_NCOLORS);
        {
            png_text text[1];
            text[0].key = "Software";
            text[0].text = "PGPLOT Graphics Subroutine Library";
            text[0].text_length = strlen(text[0].text);
            text[0].compression = PNG_TEXT_COMPRESSION_NONE;
            png_set_text(png_ptr, info_ptr, text, 1);
        }
        if (dev->trans) {
            png_byte bg_idx = 0;
            png_set_tRNS(png_ptr, info_ptr, &bg_idx, 1, NULL);
        }
        png_write_info(png_ptr, info_ptr);
        for (i = dev->h - 1; i >= 0; i--)
            png_write_row(png_ptr, &dev->pixmap[i * dev->w]);
    } else {
        /* Box-filter the supersampled pixmap down to the logical size,
         * averaging resolved RGB values.  Index 0 is the background:
         * for transparent output its samples do not contribute to the
         * averaged ink color and set the alpha (a fully background
         * pixel is fully transparent). */
        unsigned char *row = malloc((size_t)lw * (dev->trans ? 4 : 3));
        int x, y, u, v;
        const int tot = dev->ss * dev->ss;
        if (!row) {
            png_destroy_write_struct(&png_ptr, &info_ptr);
            dev->error = 1;
            if (fp != stdout) fclose(fp);
            free(filename);
            return;
        }
        png_set_IHDR(png_ptr, info_ptr, lw, lh, 8,
                     dev->trans ? PNG_COLOR_TYPE_RGBA : PNG_COLOR_TYPE_RGB,
                     PNG_INTERLACE_NONE,
                     PNG_COMPRESSION_TYPE_DEFAULT, PNG_FILTER_TYPE_DEFAULT);
        {
            png_text text[1];
            text[0].key = "Software";
            text[0].text = "PGPLOT Graphics Subroutine Library";
            text[0].text_length = strlen(text[0].text);
            text[0].compression = PNG_TEXT_COMPRESSION_NONE;
            png_set_text(png_ptr, info_ptr, text, 1);
        }
        png_write_info(png_ptr, info_ptr);
        for (y = 0; y < lh; y++) {
            unsigned char *p = row;
            int phy = (lh - 1 - y) * dev->ss;
            for (x = 0; x < lw; x++) {
                int rx = 0, gx = 0, bx = 0, n = 0;
                int px = x * dev->ss;
                for (v = 0; v < dev->ss; v++)
                    for (u = 0; u < dev->ss; u++) {
                        pn_color_idx idx =
                            dev->pixmap[(phy + v) * dev->w + px + u];
                        if (dev->trans && idx == 0)
                            continue;
                        n++;
                        rx += dev->ctable[idx * 3 + 0];
                        gx += dev->ctable[idx * 3 + 1];
                        bx += dev->ctable[idx * 3 + 2];
                    }
                if (n == 0) {
                    *p++ = 0; *p++ = 0; *p++ = 0;
                    if (dev->trans) *p++ = 0;
                } else {
                    *p++ = (unsigned char)((rx + n / 2) / n);
                    *p++ = (unsigned char)((gx + n / 2) / n);
                    *p++ = (unsigned char)((bx + n / 2) / n);
                    if (dev->trans)
                        *p++ = (unsigned char)((255 * n + tot / 2) / tot);
                }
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
         * physical width stays PN_BASE_WIDTH/PN_BASE_DPI inches, and
         * the supersample factor scales it onto the physical surface,
         * which makes GRPCKG scale line widths, character sizes and
         * markers automatically. */
        int w, h, ss = pn_ss();
        pn_env_size(&w, &h);
        rbuf[0] = PN_BASE_DPI * ((float)w / PN_BASE_WIDTH) * ss;
        rbuf[1] = rbuf[0];
        rbuf[2] = 1.0f;
        *nbuf = 3;
        return;
    }

    case 4:
        pgstr_assign(chr, chr_cap, PN_CAPABILITIES,
                     (int)strlen(PN_CAPABILITIES));
        *lchr = (int)strlen(PN_CAPABILITIES);
        return;

    case 5:
        pgstr_assign(chr, chr_cap, PN_DEFAULT_FILENAME,
                     (int)strlen(PN_DEFAULT_FILENAME));
        *lchr = (int)strlen(PN_DEFAULT_FILENAME);
        return;

    case 6: {
        /* View surface: the logical size from the environment scaled
         * by the supersample factor -- GRPCKG sees the physical
         * pixmap; the box filter at write time returns the output to
         * the logical size. */
        int w, h, ss = pn_ss();
        pn_env_size(&w, &h);
        rbuf[0] = 0.0f;
        rbuf[1] = (float)(w * ss - 1);
        rbuf[2] = 0.0f;
        rbuf[3] = (float)(h * ss - 1);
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
        dev->pixmap = NULL;
        dev->trans = (*mode & PN_TRANS_ON) ? 1 : 0;
        dev->ss = pn_default_ss;
        rbuf[0] = (float)devnum;
        rbuf[1] = 1.0f;
        *nbuf = 2;
        return;
    }

    case 10: { /* Close device */
        pn_device *dev = PN_DEV;
        int devnum = dev->devnum;
        free(dev->filename);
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
        pn_draw_line(PN_DEV, (int)rbuf[0], (int)rbuf[1],
                     (int)rbuf[2], (int)rbuf[3], PN_DEV->cindex);
        return;

    case 13: /* Draw dot */
        if (!PN_DEV->error)
            pn_set_pixel(PN_DEV, (int)rbuf[0], (int)rbuf[1],
                         PN_DEV->cindex);
        return;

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

    case 21: /* Set color representation */
        pn_set_crep(PN_DEV, (int)rbuf[0],
                    (pn_color_comp)(rbuf[1] * 255.0f),
                    (pn_color_comp)(rbuf[2] * 255.0f),
                    (pn_color_comp)(rbuf[3] * 255.0f));
        return;

    case 24: /* Rectangle fill */
        pn_fill_rect(PN_DEV, (int)rbuf[0], (int)rbuf[1],
                     (int)rbuf[2], (int)rbuf[3], PN_DEV->cindex);
        return;

    case 26: { /* Line of pixels */
        int x = (int)rbuf[0], y = (int)rbuf[1];
        for (i = 0; i < *nbuf - 2; i++)
            pn_set_pixel(PN_DEV, x + i, y, (pn_color_idx)rbuf[i + 2]);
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

    default:
        fprintf(stderr, "%s: unhandled opcode = %d\n", pn_ident(), *ifunc);
        *nbuf = -1;
    }
}
