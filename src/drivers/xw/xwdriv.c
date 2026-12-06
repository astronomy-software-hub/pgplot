/* xwdriv.c -- PGPLOT X11 (XWINDOW / XSERVE) driver for the C99
 * rewrite.
 *
 * Compatible with the original /XWINDOW device type: Xlib only,
 * backing pixmap, per-device window, cursor/band support, area scroll.
 * Unlike the original it does NOT launch or talk to pgxwin_server;
 * /XSERVE is accepted as an alias and behaves like /XWINDOW for the
 * lifetime of the process (the window is held open on close until the
 * user dismisses it, PGPLOT_XW_HOLD=0 to skip).
 *
 * Device names (opcode 1): the same strings as the original driver so
 * that type-name matching is identical.
 */
#include "pgplot/pgplot_config.h"

#if PGPLOT_WITH_X11

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>

#include "pgprot.h"
#include "pgstr.h"

#define XW_MAXDEV 8
#define XW_NCOLORS 256
#define XW_DEF_WIDTH 867
#define XW_DEF_ASPECT (8.5 / 11.0)
#define XW_DEF_HEIGHT ((int)(XW_DEF_WIDTH * XW_DEF_ASPECT))

static const char *xw_name = "XWINDOW (X window window@node:display.screen/xw)";
static const char *xw_name_serve =
    "XSERVE  (A /XWINDOW window that persists for re-use)";

typedef struct xw_dev {
    Display *display;
    int screen;
    Window window;
    Pixmap pixmap;
    GC gc;          /* normal drawing */
    GC gc_band;     /* XOR rubber band */
    XFontStruct *font;
    int w, h;           /* window size */
    int xmargin, ymargin;
    float xpix_per_inch, ypix_per_inch;
    int bad_device;
    int open;
    int cindex;
    unsigned char rgb[XW_NCOLORS][3];   /* colour representations */
    unsigned long xpix[XW_NCOLORS];     /* allocated X pixels */
    unsigned char xvalid[XW_NCOLORS];
    float lw;
    /* polygon fill accumulation */
    int poly_left;
    XPoint *poly_pts;
    int poly_n, poly_cap;
    /* page state */
    int npages;
} xw_dev;

static xw_dev *xw_devs[XW_MAXDEV];
static int xw_active = -1;
static int xw_first = 1;
static int xw_hold = -1;

static void xw_init(void)
{
    if (!xw_first)
        return;
    xw_first = 0;
    memset(xw_devs, 0, sizeof(xw_devs));
}

/* default palette per device (screen convention: white on black) */
static void xw_default_palette(xw_dev *dev)
{
    static const unsigned char base[16][3] = {
        {   0,   0,   0 }, { 255, 255, 255 }, { 255,   0,   0 },
        {   0, 255,   0 }, {   0,   0, 255 }, {   0, 255, 255 },
        { 255,   0, 255 }, { 255, 255,   0 }, { 255, 128,   0 },
        { 128, 255,   0 }, {   0, 255, 128 }, {   0, 128, 255 },
        { 128,   0, 255 }, { 255,   0, 128 }, {  85,  85,  85 },
        { 170, 170, 170 }
    };
    int i;
    for (i = 0; i < 16; i++) {
        dev->rgb[i][0] = base[i][0];
        dev->rgb[i][1] = base[i][1];
        dev->rgb[i][2] = base[i][2];
        dev->xvalid[i] = 0;
    }
    for (i = 16; i < XW_NCOLORS; i++) {
        unsigned char v = (unsigned char)((i - 16) * 255 /
                                          (XW_NCOLORS - 17));
        dev->rgb[i][0] = v;
        dev->rgb[i][1] = v;
        dev->rgb[i][2] = v;
        dev->xvalid[i] = 0;
    }
    dev->cindex = 1;
}

static unsigned long xw_xpixel(xw_dev *dev, int ci)
{
    XColor c;
    if (ci < 0 || ci >= XW_NCOLORS)
        ci = 0;
    if (dev->xvalid[ci])
        return dev->xpix[ci];
    c.red = (unsigned short)(dev->rgb[ci][0] * 257);
    c.green = (unsigned short)(dev->rgb[ci][1] * 257);
    c.blue = (unsigned short)(dev->rgb[ci][2] * 257);
    c.flags = DoRed | DoGreen | DoBlue;
    if (XAllocColor(dev->display, DefaultColormap(dev->display, dev->screen),
                    &c)) {
        dev->xpix[ci] = c.pixel;
    } else {
        /* fall back to the closest already-allocated colour (or black) */
        dev->xpix[ci] = BlackPixel(dev->display, dev->screen);
    }
    dev->xvalid[ci] = 1;
    return dev->xpix[ci];
}

static void xw_set_fg(xw_dev *dev, GC gc, int ci)
{
    XSetForeground(dev->display, gc, xw_xpixel(dev, ci));
}

static xw_dev *xw_cur(void)
{
    if (xw_active < 0)
        return NULL;
    return xw_devs[xw_active];
}

/* Copy the backing pixmap to the window. */
static void xw_update(xw_dev *dev)
{
    if (dev == NULL || dev->bad_device || !dev->open)
        return;
    XCopyArea(dev->display, dev->pixmap, dev->window, dev->gc,
              0, 0, (unsigned)dev->w, (unsigned)dev->h, 0, 0);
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
    if (n == 0 || strncmp(buf, "window", 6) == 0)
        return NULL;   /* use the default display (DISPLAY env) */
    return buf;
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
    dev->w = XW_DEF_WIDTH;
    dev->h = XW_DEF_HEIGHT;
    dev->xpix_per_inch =
        25.4f * (float)DisplayWidth(dev->display, scr) /
        (float)DisplayWidthMM(dev->display, scr);
    dev->ypix_per_inch =
        25.4f * (float)DisplayHeight(dev->display, scr) /
        (float)DisplayHeightMM(dev->display, scr);
    if (dev->xpix_per_inch <= 1.0f)
        dev->xpix_per_inch = 72.0f;
    if (dev->ypix_per_inch <= 1.0f)
        dev->ypix_per_inch = 72.0f;
    dev->xmargin = (int)(0.25f * dev->xpix_per_inch + 0.5f);
    dev->ymargin = (int)(0.25f * dev->ypix_per_inch + 0.5f);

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
    XMapWindow(dev->display, dev->window);

    dev->pixmap = XCreatePixmap(dev->display, dev->window,
                                (unsigned)dev->w, (unsigned)dev->h,
                                (unsigned)DefaultDepth(dev->display, scr));
    dev->gc = XCreateGC(dev->display, dev->pixmap, 0, NULL);
    dev->gc_band = XCreateGC(dev->display, dev->window, 0, NULL);
    XSetFunction(dev->display, dev->gc_band, GXxor);
    XSetForeground(dev->display, dev->gc_band,
                   WhitePixel(dev->display, scr));
    dev->font = XLoadQueryFont(dev->display, "fixed");
    if (dev->font)
        XSetFont(dev->display, dev->gc, dev->font->fid);
    dev->lw = 1.0f;
    xw_default_palette(dev);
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
                     * retained backing pixmap. */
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
    if (dev->gc)
        XFreeGC(dev->display, dev->gc);
    if (dev->font)
        XFreeFont(dev->display, dev->font);
    if (dev->pixmap)
        XFreePixmap(dev->display, dev->pixmap);
    if (dev->window)
        XDestroyWindow(dev->display, dev->window);
    if (dev->display)
        XCloseDisplay(dev->display);
    free(dev->poly_pts);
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
    if (w != dev->w || h != dev->h || dev->pixmap == 0) {
        if (dev->pixmap)
            XFreePixmap(dev->display, dev->pixmap);
        dev->w = w;
        dev->h = h;
        dev->pixmap = XCreatePixmap(dev->display, dev->window,
                                    (unsigned)dev->w, (unsigned)dev->h,
                                    (unsigned)DefaultDepth(dev->display,
                                                           dev->screen));
        XResizeWindow(dev->display, dev->window, (unsigned)dev->w,
                      (unsigned)dev->h);
    }
    /* Clear to background (colour index 0). */
    xw_set_fg(dev, dev->gc, 0);
    XFillRectangle(dev->display, dev->pixmap, dev->gc, 0, 0,
                   (unsigned)dev->w, (unsigned)dev->h);
    xw_set_fg(dev, dev->gc, 1);
    dev->npages++;
    XFlush(dev->display);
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
    xw_dev *dev = xw_cur();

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

    case 3:
        rbuf[0] = dev ? dev->xpix_per_inch : 1.0f;
        rbuf[1] = dev ? dev->ypix_per_inch : 1.0f;
        rbuf[2] = 1.0f;
        *nbuf = 3;
        return;

    case 4:
        pgstr_assign(chr, chr_cap, "ICNATRPNYNS", 11);
        *lchr = 11;
        return;

    case 5:
        pgstr_assign(chr, chr_cap, "", 0);
        *lchr = 0;
        return;

    case 6:
        if (dev) {
            rbuf[0] = 0.0f;
            rbuf[1] = (float)(dev->w - 2 * dev->xmargin);
            rbuf[2] = 0.0f;
            rbuf[3] = (float)(dev->h - 2 * dev->ymargin);
        } else {
            rbuf[0] = 0.0f;
            rbuf[1] = (float)XW_DEF_WIDTH;
            rbuf[2] = 0.0f;
            rbuf[3] = (float)XW_DEF_HEIGHT;
        }
        *nbuf = 4;
        return;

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
        if (dev && dev->pixmap && !dev->bad_device) {
            XDrawLine(dev->display, dev->pixmap, dev->gc,
                      nintf_(rbuf[0]), dev->h - 1 - nintf_(rbuf[1]),
                      nintf_(rbuf[2]), dev->h - 1 - nintf_(rbuf[3]));
        }
        return;

    case 13: /* Draw dot */
        if (dev && dev->pixmap && !dev->bad_device) {
            XDrawPoint(dev->display, dev->pixmap, dev->gc,
                       nintf_(rbuf[0]), dev->h - 1 - nintf_(rbuf[1]));
        }
        return;

    case 14: /* End picture */
        if (dev)
            xw_update(dev);
        return;

    case 15: /* Set color index */
        if (dev) {
            dev->cindex = nintf_(rbuf[0]);
            xw_set_fg(dev, dev->gc, dev->cindex);
        }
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

    case 20: /* Polygon fill */
        if (!dev || !dev->pixmap)
            return;
        if (dev->poly_left < 0) {
            dev->poly_left = nintf_(rbuf[0]);
            dev->poly_n = 0;
            return;
        }
        dev->poly_left--;
        if (dev->poly_n + 1 > dev->poly_cap) {
            dev->poly_cap = dev->poly_cap ? dev->poly_cap * 2 : 64;
            dev->poly_pts = realloc(dev->poly_pts,
                                    (size_t)dev->poly_cap * sizeof(XPoint));
        }
        if (dev->poly_pts == NULL) {
            dev->poly_left = -1;
            return;
        }
        dev->poly_pts[dev->poly_n].x = (short)nintf_(rbuf[0]);
        dev->poly_pts[dev->poly_n].y =
            (short)(dev->h - 1 - nintf_(rbuf[1]));
        dev->poly_n++;
        if (dev->poly_left == 0) {
            if (dev->poly_n >= 3)
                XFillPolygon(dev->display, dev->pixmap, dev->gc,
                             dev->poly_pts, dev->poly_n, Complex,
                             CoordModeOrigin);
            dev->poly_left = -1;
            dev->poly_n = 0;
        }
        return;

    case 21: /* Set color representation */
        if (!dev)
            return;
        {
            int ci = nintf_(rbuf[0]);
            if (ci >= 0 && ci < XW_NCOLORS) {
                dev->rgb[ci][0] = (unsigned char)(rbuf[1] * 255.0f);
                dev->rgb[ci][1] = (unsigned char)(rbuf[2] * 255.0f);
                dev->rgb[ci][2] = (unsigned char)(rbuf[3] * 255.0f);
                dev->xvalid[ci] = 0;
                if (ci == dev->cindex)
                    xw_set_fg(dev, dev->gc, ci);
            }
        }
        return;

    case 22: /* Set line width */
        if (!dev)
            return;
        dev->lw = rbuf[0];
        XSetLineAttributes(dev->display, dev->gc,
                           (unsigned)(dev->lw * 0.005 *
                                      dev->xpix_per_inch + 0.5),
                           LineSolid, CapRound, JoinRound);
        return;

    case 23: /* Escape */
        return;

    case 24: /* Rectangle fill */
        if (dev && dev->pixmap) {
            int x0 = nintf_(rbuf[0]), y0 = nintf_(rbuf[1]);
            int x1 = nintf_(rbuf[2]), y1 = nintf_(rbuf[3]);
            XFillRectangle(dev->display, dev->pixmap, dev->gc, x0,
                           dev->h - 1 - y1, (unsigned)(x1 - x0 + 1),
                           (unsigned)(y1 - y0 + 1));
        }
        return;

    case 26: { /* Line of pixels */
        int i;
        if (!dev || !dev->pixmap)
            return;
        {
            int x = nintf_(rbuf[0]);
            int y = nintf_(rbuf[1]);
            unsigned int depth = (unsigned int)DefaultDepth(dev->display,
                                                           dev->screen);
            XImage *img = XCreateImage(dev->display,
                                       DefaultVisual(dev->display,
                                                     dev->screen),
                                       depth, ZPixmap, 0, NULL,
                                       (unsigned)*nbuf - 2, 1, 32, 0);
            if (!img)
                return;
            img->data = calloc((size_t)img->bytes_per_line, 1);
            if (!img->data) {
                XDestroyImage(img);
                return;
            }
            for (i = 0; i < *nbuf - 2; i++)
                XPutPixel(img, i, 0, xw_xpixel(dev, nintf_(rbuf[i + 2])));
            XPutImage(dev->display, dev->pixmap, dev->gc, img, 0, 0,
                      x, dev->h - 1 - y,
                      (unsigned)*nbuf - 2, 1);
            XDestroyImage(img);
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
        rbuf[1] = dev->rgb[ci][0] / 255.0f;
        rbuf[2] = dev->rgb[ci][1] / 255.0f;
        rbuf[3] = dev->rgb[ci][2] / 255.0f;
        *nbuf = 4;
        return;
    }

    case 30: /* Scroll rectangle */
        if (dev && dev->pixmap) {
            int dx = nintf_(rbuf[4]);
            int dy = nintf_(rbuf[5]);
            int x1 = nintf_(rbuf[0]), y1 = nintf_(rbuf[1]);
            int x2 = nintf_(rbuf[2]), y2 = nintf_(rbuf[3]);
            int w = x2 - x1 + 1;
            int h = y2 - y1 + 1;
            XCopyArea(dev->display, dev->pixmap, dev->pixmap, dev->gc,
                      x1, dev->h - 1 - y2, (unsigned)w, (unsigned)h,
                      x1 + dx, dev->h - 1 - y2 - dy);
            xw_update(dev);
        }
        return;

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
