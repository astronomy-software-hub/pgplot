/* xwdriv.c -- PGPLOT X11 window driver (/XWINDOW, /XSERVE).
 *
 * Rendering through the shared analytic-coverage engine
 * (raster_aa.h): the plot lives in a client-side premultiplied RGBA
 * buffer that is pushed to the window as a ZPixmap XImage (repainted
 * from the buffer on Expose).  This replaces the server-side Pixmap
 * and XDraw* calls, bringing anti-aliased strokes, polygon fill,
 * native thick lines and (when built with FreeType) outline text to
 * the window.
 *
 * Capabilities include cursor with rubber band, area scroll, image
 * rows.  The window is mapped only after its first frame is pushed,
 * so the window manager never latches an empty frame.
 *
 * Default window 1200x960 at 120 dpi (the plot's physical width stays
 * 10 inches; PGPLOT_XW_WIDTH/HEIGHT override).  PGPLOT_XW_HOLD=0
 * skips the linger-on-close wait (default: wait for the user).
 */
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#include "pgplot/pgplot_config.h"
#include "pgprot.h"
#include "pgstr.h"
#include "../raster_aa.h"
#ifdef PN_HAVE_FREETYPE
#include "../text_ft.h"
#endif

#if PGPLOT_WITH_X11

#define XW_MAXDEV 8
#define XW_NCOLORS 256
#define XW_DEF_WIDTH 1200
#define XW_DEF_HEIGHT 960
#define XW_BASE_WIDTH 1200
#define XW_BASE_DPI 120.0f

static const char *xw_name = "XWINDOW (X window window@node:display.screen/xw)";
static const char *xw_name_serve =
    "XSERVE  (A /XWINDOW window that persists for re-use)";

typedef struct xw_dev {
    Display *display;
    int screen;
    Window window;
    GC gc_band;         /* XOR rubber band */
    XImage *img;        /* ZPixmap conversion of the engine buffer */
    int w, h;
    int bad_device;
    int open;
    pnr_ctx rc;         /* premultiplied RGBA buffer (raster_aa) */
    int npages;
    int fnpts, fptgot;  /* polygon fill state (opcode 20) */
    float fvx[256], fvy[256];
} xw_dev;

static xw_dev *xw_devs[XW_MAXDEV];
static int xw_active = -1;
static int xw_first = 1;
static int xw_hold = -1;

static xw_dev *xw_cur(void)
{
    if (xw_active < 0)
        return NULL;
    return xw_devs[xw_active];
}

static void xw_init(void)
{
    int i;
    if (!xw_first)
        return;
    xw_first = 0;
    for (i = 0; i < XW_MAXDEV; i++)
        xw_devs[i] = NULL;
}

/* Push the engine buffer to the window as a ZPixmap XImage.  The
 * image keeps its own packed data (bytes B,G,R,pad for LSB-first
 * TrueColor); rebuilt whenever the buffer size changes. */
static void xw_push_image(xw_dev *dev)
{
    Visual *vis = DefaultVisual(dev->display, dev->screen);
    unsigned long rmask = vis->red_mask, gmask = vis->green_mask,
                  bmask = vis->blue_mask;
    int i, x, y;
    unsigned char *dst;
    int rr, gg, bb;

    if (dev->img != NULL &&
        (dev->img->width != dev->rc.w || dev->img->height != dev->rc.h)) {
        XDestroyImage(dev->img);
        dev->img = NULL;
    }
    if (dev->img == NULL) {
        dev->img = XCreateImage(dev->display, vis,
                                (unsigned)DefaultDepth(dev->display,
                                                       dev->screen),
                                ZPixmap, 0, NULL,
                                (unsigned)dev->rc.w, (unsigned)dev->rc.h,
                                32, 0);
        if (dev->img == NULL)
            return;
        dev->img->data = malloc(dev->img->bytes_per_line *
                                (size_t)dev->rc.h);
        if (dev->img->data == NULL) {
            XDestroyImage(dev->img);
            dev->img = NULL;
            return;
        }
        dev->img->byte_order = LSBFirst;
    }
    /* Channel shifts come from the visual masks and are recomputed on
     * every push: they only exist inside this function, and skipping
     * the scan made later pushes shift by the uninitialized value.
     * Take the LOWEST set bit of each mask; keeping the last match
     * would yield the highest bit instead. */
    rr = gg = bb = -1;
    for (i = 0; i < 32; i++) {
        if (rr < 0 && (rmask & (1UL << i))) rr = i;
        if (gg < 0 && (gmask & (1UL << i))) gg = i;
        if (bb < 0 && (bmask & (1UL << i))) bb = i;
    }
    if (rr < 0) rr = 16;
    if (gg < 0) gg = 8;
    if (bb < 0) bb = 0;
    dst = (unsigned char *)dev->img->data;
    for (y = 0; y < dev->rc.h; y++) {
        /* engine row 0 is at the bottom; image rows start at top */
        const unsigned char *src =
            &dev->rc.px[(size_t)(dev->rc.h - 1 - y) * dev->rc.w * 4];
        unsigned char *out = dst + (size_t)y * dev->img->bytes_per_line;
        for (x = 0; x < dev->rc.w; x++, src += 4, out += 4) {
            unsigned long pix = ((unsigned long)src[0] << rr) |
                                ((unsigned long)src[1] << gg) |
                                ((unsigned long)src[2] << bb);
            out[0] = (unsigned char)(pix & 0xFF);
            out[1] = (unsigned char)((pix >> 8) & 0xFF);
            out[2] = (unsigned char)((pix >> 16) & 0xFF);
            out[3] = (unsigned char)((pix >> 24) & 0xFF);
        }
    }
    XPutImage(dev->display, dev->window, DefaultGC(dev->display,
                                                   dev->screen),
              dev->img, 0, 0, 0, 0, (unsigned)dev->rc.w,
              (unsigned)dev->rc.h);
}

/* Copy the engine buffer to the window. */
static void xw_update(xw_dev *dev)
{
    if (dev == NULL || dev->bad_device || !dev->open || dev->rc.px == NULL)
        return;
    xw_push_image(dev);
    XFlush(dev->display);
}

/* Parse the device part of "window@node:display.screen/xw":
 * accept "@display" or "display" prefixes; default = current display. */
static const char *xw_parse_display(const char *chr, int lchr, char *buf,
                                    int bufsz)
{
    int i, start = 0, n = 0;
    for (i = 0; i < lchr; i++) {
        if (chr[i] == '@') {
            start = i + 1;
            break;
        }
    }
    for (i = start; i < lchr && n < bufsz - 1; i++) {
        if (chr[i] == '/')
            break;
        buf[n++] = chr[i];
    }
    /* trim blanks (the default file name is a blank string) */
    while (n > 0 && buf[n - 1] == ' ')
        n--;
    buf[n] = '\0';
    /* Only a real display spec (contains ':') selects a display;
     * anything else (a file name from "name/XWINDOW", "window", ...)
     * falls back to the default DISPLAY. */
    if (n == 0 || strncmp(buf, "window", 6) == 0 ||
        strchr(buf, ':') == NULL)
        return NULL;
    return buf;
}

/* Environment window size (PGPLOT_XW_WIDTH/HEIGHT, >= 200). */
static void xw_env_size(int *w, int *h)
{
    int lv;
    char instr[80];
    *w = XW_DEF_WIDTH;
    *h = XW_DEF_HEIGHT;
    grgenv_("XW_WIDTH", instr, &lv, 8, (int)sizeof(instr));
    if (lv > 0) {
        int p = 1, v = grctoi_(instr, &p, lv);
        if (v >= 200) *w = v;
    }
    grgenv_("XW_HEIGHT", instr, &lv, 9, (int)sizeof(instr));
    if (lv > 0) {
        int p = 1, v = grctoi_(instr, &p, lv);
        if (v >= 200) *h = v;
    }
}

static int xw_open_workstation(const int *mode, float *rbuf, int *nbuf,
                               char *chr, int *lchr)
{
    int devnum = -1;
    int i;
    xw_dev *dev;
    char dispbuf[128];
    const char *dispspec;
    int scr;

    for (i = 0; i < XW_MAXDEV; i++) {
        if (xw_devs[i] == NULL) {
            devnum = i;
            break;
        }
    }
    if (devnum < 0) {
        *nbuf = 2;
        rbuf[0] = 0.0f;
        rbuf[1] = 0.0f;
        grwarn_("maximum number of X11 devices exceeded", 39);
        return 0;
    }

    dispspec = xw_parse_display(chr, *lchr, dispbuf, (int)sizeof(dispbuf));
    dev = calloc(1, sizeof(xw_dev));
    if (dev == NULL) {
        rbuf[0] = 0.0f;
        rbuf[1] = 0.0f;
        *nbuf = 2;
        return 0;
    }
    dev->display = XOpenDisplay(dispspec);
    if (dev->display == NULL) {
        char msg[160];
        int ml = snprintf(msg, sizeof(msg),
                          "XWDRIV: cannot open display %.100s",
                          dispspec ? dispspec : "(default)");
        grwarn_(msg, ml);
        free(dev);
        rbuf[0] = 0.0f;
        rbuf[1] = 0.0f;
        *nbuf = 2;
        return 0;
    }
    dev->screen = DefaultScreen(dev->display);
    scr = dev->screen;
    {
        int w, h;
        xw_env_size(&w, &h);
        dev->rc.w = w;
        dev->rc.h = h;
        dev->rc.dpi = XW_BASE_DPI * ((float)w / (float)XW_BASE_WIDTH);
        pnr_set_lw_units(&dev->rc, 1);
    }
    dev->w = dev->rc.w;
    dev->h = dev->rc.h;

    /* Default palette in the engine context (16 named + gray ramp). */
    for (i = 0; i < 16; i++) {
        static const unsigned char base[16][3] = {
            {   0,   0,   0 }, { 255, 255, 255 }, { 255,   0,   0 },
            {   0, 255,   0 }, {   0,   0, 255 }, {   0, 255, 255 },
            { 255,   0, 255 }, { 255, 255,   0 }, { 255, 128,   0 },
            { 128, 255,   0 }, {   0, 255, 128 }, {   0, 128, 255 },
            { 128,   0, 255 }, { 255,   0, 128 }, {  85,  85,  85 },
            { 170, 170, 170 }
        };
        pnr_set_crep(&dev->rc, i, base[i][0] / 255.0f,
                     base[i][1] / 255.0f, base[i][2] / 255.0f);
    }
    for (i = 16; i < XW_NCOLORS; i++) {
        float v = (float)((i - 16) * 255 / (XW_NCOLORS - 17)) / 255.0f;
        pnr_set_crep(&dev->rc, i, v, v, v);
    }

    dev->window = XCreateSimpleWindow(
        dev->display, RootWindow(dev->display, scr), 10, 10,
        (unsigned)dev->w, (unsigned)dev->h, 0,
        BlackPixel(dev->display, scr), BlackPixel(dev->display, scr));
    if (dev->window == 0) {
        XCloseDisplay(dev->display);
        free(dev);
        rbuf[0] = 0.0f;
        rbuf[1] = 0.0f;
        *nbuf = 2;
        return 0;
    }
    XStoreName(dev->display, dev->window,
               (*mode == 2) ? "PGPLOT /XSERVE" : "PGPLOT /XWINDOW");
    XSelectInput(dev->display, dev->window,
                 StructureNotifyMask | ExposureMask | KeyPressMask |
                 ButtonPressMask | ButtonReleaseMask | PointerMotionMask);

    dev->gc_band = XCreateGC(dev->display, dev->window, 0, NULL);
    XSetFunction(dev->display, dev->gc_band, GXxor);
    XSetForeground(dev->display, dev->gc_band,
                   WhitePixel(dev->display, scr));

    /* First frame before mapping: the WM must never see an empty
     * window (kwin latches an undefined first frame forever). */
    if (pnr_set_size(&dev->rc, dev->rc.w, dev->rc.h)) {
        xw_push_image(dev);
        XFlush(dev->display);
    }
    XMapWindow(dev->display, dev->window);
    dev->open = 1;
    xw_devs[devnum] = dev;
    xw_active = devnum;

    rbuf[0] = (float)devnum;    /* identifier echoed by opcode 8 */
    rbuf[1] = 1.0f;
    *nbuf = 2;
    return 1;
}

static void xw_close_workstation(void)
{
    xw_dev *dev = xw_cur();
    int i;
    if (dev == NULL)
        return;
    if (!dev->bad_device) {
        XSync(dev->display, False);
        /* Hold the window open until the user dismisses it, like the
         * server-backed original; PGPLOT_XW_HOLD=0 skips the wait. */
        if (xw_hold < 0) {
            int hl;
            char tmp[16];
            grgenv_("XW_HOLD", tmp, &hl, 7, (int)sizeof(tmp));
            xw_hold = !(hl > 0 &&
                        (strncmp(tmp, "0", 1) == 0 ||
                         strncasecmp(tmp, "no", 2) == 0));
        }
        if (xw_hold) {
            XEvent ev;
            int done = 0;
            grmsg_("PGPLOT /XWINDOW: close the window or press Esc "
                   "to exit (PGPLOT_XW_HOLD=0 to skip this wait)", 86);
            while (!done) {
                XNextEvent(dev->display, &ev);
                switch (ev.type) {
                case Expose:
                    /* The server discards window contents when the
                     * window is resized or uncovered; repaint from the
                     * retained engine buffer. */
                    if (ev.xexpose.count == 0)
                        xw_update(dev);
                    break;
                case DestroyNotify:
                    dev->window = 0;    /* already destroyed by the WM */
                    done = 1;
                    break;
                case ClientMessage:
                    done = 1;
                    break;
                case KeyPress: {
                    KeySym ks = XLookupKeysym(&ev.xkey, 0);
                    if (ks == XK_Escape || ks == XK_Return ||
                        ks == XK_KP_Enter || ks == XK_q || ks == XK_Q)
                        done = 1;
                    break;
                }
                default:
                    break;
                }
            }
        }
    }
    if (dev->gc_band)
        XFreeGC(dev->display, dev->gc_band);
    if (dev->img)
        XDestroyImage(dev->img);
    if (dev->window)
        XDestroyWindow(dev->display, dev->window);
    if (dev->display)
        XCloseDisplay(dev->display);
    pnr_free(&dev->rc);
    for (i = 0; i < XW_MAXDEV; i++) {
        if (xw_devs[i] == dev) {
            xw_devs[i] = NULL;
            if (xw_active == i)
                xw_active = -1;
        }
    }
    free(dev);
}

static void xw_begin_picture(xw_dev *dev, int w, int h)
{
    if (dev == NULL)
        return;
    if (w < 1) w = XW_DEF_WIDTH;
    if (h < 1) h = XW_DEF_HEIGHT;
    dev->rc.dpi = XW_BASE_DPI * ((float)w / (float)XW_BASE_WIDTH);
    pnr_set_lw_units(&dev->rc, 1);
    if (w != dev->w || h != dev->h || dev->rc.px == NULL) {
        if (!pnr_set_size(&dev->rc, w, h))
            return;
        dev->w = w;
        dev->h = h;
        XResizeWindow(dev->display, dev->window, (unsigned)dev->w,
                      (unsigned)dev->h);
    }
    dev->npages++;
    /* The engine cleared to background; show the frame right away. */
    xw_update(dev);
}

static void xw_cursor(xw_dev *dev, float *rbuf, int *nbuf, char *chr,
                      int *lchr)
{
    XEvent ev;
    int done = 0, band_on = 0;
    int xc = dev->w / 2, yc = dev->h / 2;
    int x0 = xc, y0 = yc;
    float xw, yw;

    if (dev == NULL || dev->bad_device) {
        *nbuf = 0;
        return;
    }
    xw_update(dev);
    *lchr = 1;
    chr[0] = ' ';
    while (!done) {
        XNextEvent(dev->display, &ev);
        switch (ev.type) {
        case Expose:
            xw_update(dev);
            break;
        case MotionNotify:
            if (band_on) {
                XDrawLine(dev->display, dev->window, dev->gc_band,
                          x0, y0, xc, yc);
            }
            xc = ev.xmotion.x;
            yc = ev.xmotion.y;
            if (band_on) {
                XDrawLine(dev->display, dev->window, dev->gc_band,
                          x0, y0, xc, yc);
                XFlush(dev->display);
            }
            break;
        case ButtonPress:
            xc = ev.xbutton.x;
            yc = ev.xbutton.y;
            if (rbuf[0] != 0.0f) {      /* band mode requested */
                x0 = xc;
                y0 = yc;
                band_on = 1;
            }
            break;
        case ButtonRelease:
            xc = ev.xbutton.x;
            yc = ev.xbutton.y;
            if (band_on) {
                XDrawLine(dev->display, dev->window, dev->gc_band,
                          x0, y0, xc, yc);
                band_on = 0;
            }
            done = 1;
            break;
        case KeyPress: {
            KeySym ks = XLookupKeysym(&ev.xkey, 0);
            if (ks >= 32 && ks <= 126)
                chr[0] = (char)ks;
            else if (ks == XK_Return || ks == XK_KP_Enter)
                chr[0] = '\r';
            else if (ks == XK_Escape)
                chr[0] = 'X';
            done = 1;
            break;
        }
        case DestroyNotify:
            dev->bad_device = 1;
            *nbuf = 0;
            return;
        default:
            break;
        }
    }
    xw_update(dev);
    /* window pixel -> device coordinate (1 device unit per pixel) */
    xw = (float)xc;
    yw = (float)(dev->h - 1 - yc);
    rbuf[0] = xw;
    rbuf[1] = yw;
    *nbuf = 1;
}

void xwdriv_(const int *ifunc, float *rbuf, int *nbuf, char *chr,
             int *lchr, int chr_cap, const int *mode)
{
    xw_dev *dev = (*ifunc >= 8 && *ifunc <= 31) ? xw_cur() : NULL;

    xw_init();

    switch (*ifunc) {

    case 1: /* Device name */
        {
            const char *name = (*mode == 2) ? xw_name_serve : xw_name;
            pgstr_assign(chr, chr_cap, name, (int)strlen(name));
            *lchr = (int)strlen(name);
        }
        return;

    case 2:
        rbuf[0] = 0.0f;
        rbuf[1] = -1.0f;
        rbuf[2] = 0.0f;
        rbuf[3] = -1.0f;
        rbuf[4] = 0.0f;
        rbuf[5] = (float)(XW_NCOLORS - 1);
        *nbuf = 6;
        return;

    case 3: {
        float dpi = dev ? dev->rc.dpi
                        : XW_BASE_DPI * ((float)XW_DEF_WIDTH /
                                         (float)XW_BASE_WIDTH);
        rbuf[0] = dpi;
        rbuf[1] = dpi;
        rbuf[2] = 1.0f;
        *nbuf = 3;
        return;
    }

    case 4:
#ifdef PN_HAVE_FREETYPE
        pgstr_assign(chr, chr_cap, "ICNATRPNYNST", 12);
        *lchr = 12;
#else
        pgstr_assign(chr, chr_cap, "ICNATRPNYNS", 11);
        *lchr = 11;
#endif
        return;

    case 5:
        pgstr_assign(chr, chr_cap, "", 0);
        *lchr = 0;
        return;

    case 6: {
        int w, h;
        xw_env_size(&w, &h);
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
        xw_active = nintf_(rbuf[1]);
        return;

    case 9:
        xw_open_workstation(mode, rbuf, nbuf, chr, lchr);
        return;

    case 10:
        xw_close_workstation();
        return;

    case 11: /* Begin picture */
        if (dev)
            xw_begin_picture(dev, nintf_(rbuf[0]) + 1,
                             nintf_(rbuf[1]) + 1);
        return;

    case 12: /* Draw line */
        if (dev && dev->rc.px && !dev->bad_device)
            pnr_stroke(&dev->rc, rbuf[0], rbuf[1], rbuf[2], rbuf[3]);
        return;

    case 13: /* Draw dot */
        if (dev && dev->rc.px && !dev->bad_device)
            pnr_dot(&dev->rc, rbuf[0], rbuf[1]);
        return;

    case 14: /* End picture */
        if (dev)
            xw_update(dev);
        return;

    case 15: /* Set color index */
        if (dev)
            pnr_set_index(&dev->rc, nintf_(rbuf[0]));
        return;

    case 16: /* Flush */
        if (dev) {
            XEvent ev;
            while (XPending(dev->display)) {
                XNextEvent(dev->display, &ev);
                if (ev.type == Expose)
                    xw_update(dev);
            }
            xw_update(dev);
        }
        return;

    case 17: /* Read cursor */
        if (dev)
            xw_cursor(dev, rbuf, nbuf, chr, lchr);
        else
            *nbuf = 0;
        return;

    case 18: /* Erase alpha: no-op */
        return;

    case 19: /* Line style: software dashing at core level */
        return;

    case 20: /* Polygon fill (capability 'A'); GRFA contract */
        if (!dev || !dev->rc.px)
            return;
        if (dev->fnpts == 0) {
            int nv = nintf_(rbuf[0]);
            if (nv < 3 || nv > 256)
                return;
            dev->fnpts = nv;
            dev->fptgot = 0;
            return;
        }
        dev->fvx[dev->fptgot] = rbuf[0];
        dev->fvy[dev->fptgot] = rbuf[1];
        dev->fptgot++;
        if (dev->fptgot >= dev->fnpts) {
            pnr_fill_polygon(&dev->rc, dev->fnpts, dev->fvx, dev->fvy);
            dev->fnpts = 0;
            dev->fptgot = 0;
        }
        return;

    case 21: /* Set color representation */
        if (!dev)
            return;
        pnr_set_crep(&dev->rc, nintf_(rbuf[0]), rbuf[1], rbuf[2], rbuf[3]);
        return;

    case 22: /* Set line width */
        if (!dev)
            return;
        pnr_set_lw_units(&dev->rc, nintf_(rbuf[0]));
        return;

    case 23: /* Escape */
        return;

    case 24: /* Rectangle fill */
        if (dev && dev->rc.px)
            pnr_fill_rect(&dev->rc, rbuf[0], rbuf[1], rbuf[2], rbuf[3]);
        return;

    case 26: { /* Line of pixels */
        int i;
        if (!dev || !dev->rc.px)
            return;
        {
            int x = nintf_(rbuf[0]);
            int y = nintf_(rbuf[1]);
            for (i = 0; i < *nbuf - 2; i++)
                pnr_put_pixel(&dev->rc, x + i, y,
                              nintf_(rbuf[i + 2]));
        }
        return;
    }

    case 28: /* Markers: software at core level */
        return;

    case 29: { /* Query color representation */
        int ci;
        if (!dev) {
            *nbuf = 0;
            return;
        }
        ci = nintf_(rbuf[0]);
        if (ci < 0 || ci >= XW_NCOLORS)
            ci = 0;
        rbuf[1] = dev->rc.ctable[ci * 3 + 0] / 255.0f;
        rbuf[2] = dev->rc.ctable[ci * 3 + 1] / 255.0f;
        rbuf[3] = dev->rc.ctable[ci * 3 + 2] / 255.0f;
        *nbuf = 4;
        return;
    }

    case 30: /* Scroll rectangle: shift pixels in the engine buffer
             * (row 0 at the bottom; direct row indices). */
        if (dev && dev->rc.px) {
            int dx = nintf_(rbuf[4]);
            int dy = nintf_(rbuf[5]);
            int x1 = nintf_(rbuf[0]), y1 = nintf_(rbuf[1]);
            int x2 = nintf_(rbuf[2]), y2 = nintf_(rbuf[3]);
            int w = x2 - x1 + 1;
            int h = y2 - y1 + 1;
            unsigned char *tmp = malloc((size_t)w * (size_t)h * 4);
            int yy;
            if (!tmp)
                return;
            for (yy = 0; yy < h; yy++)
                memcpy(tmp + (size_t)yy * w * 4,
                       &dev->rc.px[(size_t)(y1 + yy) * dev->rc.w * 4 +
                                   (size_t)x1 * 4],
                       (size_t)w * 4);
            for (yy = 0; yy < h; yy++) {
                int ty = y1 + yy + dy;
                int tx = x1 + dx;
                if (ty >= 0 && ty < dev->rc.h && tx >= 0 &&
                    tx + w <= dev->rc.w)
                    memcpy(&dev->rc.px[(size_t)ty * dev->rc.w * 4 +
                                       (size_t)tx * 4],
                           tmp + (size_t)yy * w * 4, (size_t)w * 4);
            }
            free(tmp);
            xw_update(dev);
        }
        return;

#ifdef PN_HAVE_FREETYPE
    case 31: { /* Native text: draw one glyph, return its advance */
        float adv;
        if (!dev || !dev->rc.px || dev->bad_device) { *nbuf = 0; return; }
        *nbuf = 0;
        if (rbuf[6] != 0.0f) {
            float asc, desc;
            if (!pgt_ft_glyph_metrics(nintf_(rbuf[4]), nintf_(rbuf[5]),
                                      rbuf[3], &adv, &asc, &desc))
                return;
            rbuf[0] = adv;
            rbuf[1] = asc;
            rbuf[2] = desc;
            *nbuf = 1;
            return;
        }
        adv = pgt_ft_draw_glyph(&dev->rc, nintf_(rbuf[4]),
                                nintf_(rbuf[5]), rbuf[0], rbuf[1],
                                rbuf[2], rbuf[3]);
        if (adv <= 0.0f)
            return;
        rbuf[0] = adv;
        *nbuf = 1;
        return;
    }
#endif

    default:
        *nbuf = -1;
        return;
    }
}

#else /* !PGPLOT_WITH_X11 */

/* Stub so the symbol exists in no-X11 builds (never registered). */
void xwdriv_(const int *ifunc, float *rbuf, int *nbuf, char *chr,
             int *lchr, int chr_cap, const int *mode)
{
    (void)ifunc; (void)rbuf; (void)nbuf; (void)chr; (void)lchr;
    (void)chr_cap; (void)mode;
    *nbuf = -1;
}

#endif /* PGPLOT_WITH_X11 */
