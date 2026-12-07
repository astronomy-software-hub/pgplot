/* sdldriv.c -- PGPLOT SDL2 unified window driver.
 *
 * Software-raster into an RGBA pixel buffer, presented to an SDL window
 * via SDL_Texture on op14/op16. Interactive cursor/band through
 * SDL_PollEvent during op17.
 *
 * Device type: /SDL (single variant, no MODE parameter)
 * Capabilities: ICTATRQNYNS
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <SDL.h>
#include "../raster_aa.h"
#ifdef PN_HAVE_FREETYPE
#include "../text_ft.h"
#endif

#include "pgprot.h"
#include "pgstr.h"

#define SDL_DRV_MAXDEV    8
#define SDL_DRV_NCOLORS   256
#ifdef PN_HAVE_FREETYPE
#define SDL_DRV_CAPS      "ICTATRPNYNST"
#else
#define SDL_DRV_CAPS      "ICTATRPNYNS"
#endif
#define SDL_DRV_IDENT     "PGPLOT /SDL"
#define SDL_DRV_DEFNAM    ""
#define SDL_DRV_DEFAULT_W 1200
#define SDL_DRV_DEFAULT_H 960
#define SDL_DRV_BASE_W    1200    /* width at which the base dpi applies */
#define SDL_DRV_BASE_DPI  120.0f

static const char *sdl_drv_name =
    "SDL   (SDL2 window [Linux/macOS unified])";

static const unsigned char sdl_colors[] = {
      0,   0,   0,  255, 255, 255,  255,   0,   0,    0, 255,   0,
      0,   0, 255,    0, 255, 255,  255,   0, 255,  255, 255,   0,
    255, 128,   0,  128, 255,   0,    0, 255, 128,    0, 128, 255,
    128,   0, 255,  255,   0, 128,   85,  85,  85,  170, 170, 170
};

typedef struct {
    int npages;
    int open;
    SDL_Window *window;
    SDL_Renderer *renderer;
    SDL_Texture *texture;
    int tex_w, tex_h;       /* texture dimensions (window size) */
    unsigned char *scaled;  /* Lanczos-resampled frame at window size */
    int scaled_w, scaled_h;
    Uint32 *stage;          /* ABGR8888 rows top-down, for the texture */
    int stage_w, stage_h;
    pnr_ctx rc;             /* premultiplied RGBA buffer (raster_aa) */
    int needs_present;
    int fnpts, fptgot;      /* polygon fill state (opcode 20) */
    float fvx[256], fvy[256];
} sdl_dev_t;

static sdl_dev_t *sdl_devs[SDL_DRV_MAXDEV];
static int sdl_active = -1;
static int sdl_first = 1;
static int sdl_video_init;
static int sdl_hold = -1;   /* linger on close; -1 = not yet read */


static void sdl_drv_init(void)
{
    int i;
    if (!sdl_first)
        return;
    sdl_first = 0;
    memset(sdl_devs, 0, sizeof(sdl_devs));
    if (SDL_Init(SDL_INIT_VIDEO) < 0) {
        sdl_video_init = 0;
        return;
    }
    sdl_video_init = 1;
}

static void sdl_present(sdl_dev_t *dev)
{
    int x, y, ww = dev->rc.w, wh = dev->rc.h;
    const unsigned char *pix = dev->rc.px;
    if (!dev->window || !dev->renderer || dev->rc.px == NULL)
        return;
    /* On-screen resampling: if the user resized the window, resample
     * the retained frame to the window size with Lanczos-3 instead of
     * letting the texture unit stretch it. */
    if (dev->window) {
        int w, h;
        SDL_GetWindowSize(dev->window, &w, &h);
        if (w > 0 && h > 0 && (w != ww || h != wh)) {
            if (dev->scaled_w != w || dev->scaled_h != h) {
                free(dev->scaled);
                dev->scaled = malloc((size_t)w * (size_t)h * 4);
                dev->scaled_w = dev->scaled ? w : 0;
                dev->scaled_h = dev->scaled ? h : 0;
            }
            if (dev->scaled != NULL &&
                pnr_resample(dev->rc.px, dev->rc.w, dev->rc.h,
                             dev->scaled, w, h)) {
                pix = dev->scaled;
                ww = w;
                wh = h;
            }
        }
    }
    /* Recreate the texture when the target size changes. */
    if (dev->texture == NULL || dev->tex_w != ww || dev->tex_h != wh) {
        if (dev->texture)
            SDL_DestroyTexture(dev->texture);
        dev->texture = SDL_CreateTexture(dev->renderer,
            SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_STREAMING,
            ww, wh);
        dev->tex_w = ww;
        dev->tex_h = wh;
        if (dev->texture == NULL)
            return;
    }
    if (dev->stage == NULL || dev->stage_w != ww || dev->stage_h != wh) {
        free(dev->stage);
        dev->stage = malloc((size_t)ww * (size_t)wh * sizeof(Uint32));
        dev->stage_w = dev->stage ? ww : 0;
        dev->stage_h = dev->stage ? wh : 0;
        if (dev->stage == NULL)
            return;
    }
    /* Frame buffer: premultiplied RGBA, row 0 at the bottom.  The
     * window is opaque, alpha 255 everywhere, so premultiplied values
     * pass straight through; SDL_PIXELFORMAT_ABGR8888 packs channels
     * as A:B:G:R from the most significant byte. */
    for (y = 0; y < wh; y++) {
        const unsigned char *src =
            &pix[(size_t)(wh - 1 - y) * (size_t)ww * 4];
        Uint32 *dst = &dev->stage[(size_t)y * (size_t)ww];
        for (x = 0; x < ww; x++, src += 4)
            dst[x] = 0xFF000000u | ((Uint32)src[2] << 16) |
                     ((Uint32)src[1] << 8) | (Uint32)src[0];
    }
    SDL_UpdateTexture(dev->texture, NULL, dev->stage,
                      ww * sizeof(Uint32));
    SDL_RenderClear(dev->renderer);
    SDL_RenderCopy(dev->renderer, dev->texture, NULL, NULL);
    SDL_RenderPresent(dev->renderer);
    dev->needs_present = 0;
}

void sdldriv_(const int *ifunc, float *rbuf, int *nbuf, char *chr,
              int *lchr, int chr_cap, const int *mode)
{
    sdl_dev_t *dev;
    int i;

    (void)mode;
    sdl_drv_init();

    if (*ifunc >= 8 && *ifunc <= 31 && sdl_active >= 0)
        dev = sdl_devs[sdl_active];
    else
        dev = NULL;

    switch (*ifunc) {

    case 1: /* Device name */
        pgstr_assign(chr, chr_cap, sdl_drv_name, (int)strlen(sdl_drv_name));
        *lchr = (int)strlen(sdl_drv_name);
        return;

    case 2:
        rbuf[0] = 0.0f; rbuf[1] = -1.0f;
        rbuf[2] = 0.0f; rbuf[3] = -1.0f;
        rbuf[4] = 0.0f; rbuf[5] = 255.0f;
        *nbuf = 6;
        return;

    case 3: /* Resolution: dpi follows the window width so the plot's
             * physical width stays 10 inches (120 dpi at 1200 px). */
        rbuf[0] = SDL_DRV_BASE_DPI * ((float)SDL_DRV_DEFAULT_W /
                                      (float)SDL_DRV_BASE_W);
        rbuf[1] = rbuf[0];
        rbuf[2] = 1.0f;
        *nbuf = 3;
        return;

    case 4: /* Capabilities */
        pgstr_assign(chr, chr_cap, SDL_DRV_CAPS,
                     (int)strlen(SDL_DRV_CAPS));
        *lchr = (int)strlen(SDL_DRV_CAPS);
        return;

    case 5: /* Default file name (none for window) */
        pgstr_assign(chr, chr_cap, SDL_DRV_DEFNAM,
                     (int)strlen(SDL_DRV_DEFNAM));
        *lchr = (int)strlen(SDL_DRV_DEFNAM);
        return;

    case 6: { /* Default size (PGPLOT_SDL_WIDTH/HEIGHT override) */
        int w = SDL_DRV_DEFAULT_W, h = SDL_DRV_DEFAULT_H, lv;
        char instr[80];
        grgenv_("SDL_WIDTH", instr, &lv, 9, (int)sizeof(instr));
        if (lv > 0) {
            int p = 1, v = grctoi_(instr, &p, lv);
            if (v >= 200) w = v;
        }
        grgenv_("SDL_HEIGHT", instr, &lv, 10, (int)sizeof(instr));
        if (lv > 0) {
            int p = 1, v = grctoi_(instr, &p, lv);
            if (v >= 200) h = v;
        }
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

    case 8: /* Select plot: rbuf[1] is the identifier returned by
             * opcode 9 (the device number, 0-based) */
        sdl_active = nintf_(rbuf[1]);
        return;

    case 9: { /* Open workstation */
        int devnum = -1;
        sdl_dev_t *newdev;
        for (i = 0; i < SDL_DRV_MAXDEV; i++) {
            if (sdl_devs[i] == NULL) { devnum = i; break; }
        }
        if (devnum < 0) {
            rbuf[1] = 0.0f;
            return;
        }
        if (!sdl_video_init) {
            grwarn_("SDL2 video not available", 24);
            rbuf[1] = 0.0f;
            return;
        }
        newdev = calloc(1, sizeof(sdl_dev_t));
        if (!newdev) { rbuf[1] = 0.0f; return; }
        for (i = 0; i < 16; i++)
            pnr_set_crep(&newdev->rc, i, sdl_colors[i * 3 + 0] / 255.0f,
                         sdl_colors[i * 3 + 1] / 255.0f,
                         sdl_colors[i * 3 + 2] / 255.0f);
        for (i = 16; i < SDL_DRV_NCOLORS; i++) {
            unsigned char v = (unsigned char)
                ((i - 16) * 255 / (SDL_DRV_NCOLORS - 17));
            pnr_set_crep(&newdev->rc, i, v / 255.0f, v / 255.0f,
                         v / 255.0f);
        }
        {
            int w = SDL_DRV_DEFAULT_W, h = SDL_DRV_DEFAULT_H, lv;
            char instr[80];
            grgenv_("SDL_WIDTH", instr, &lv, 9, (int)sizeof(instr));
            if (lv > 0) {
                int p = 1, v = grctoi_(instr, &p, lv);
                if (v >= 200) w = v;
            }
            grgenv_("SDL_HEIGHT", instr, &lv, 10, (int)sizeof(instr));
            if (lv > 0) {
                int p = 1, v = grctoi_(instr, &p, lv);
                if (v >= 200) h = v;
            }
            newdev->rc.w = w;
            newdev->rc.h = h;
            newdev->rc.dpi = SDL_DRV_BASE_DPI * ((float)w /
                                                 (float)SDL_DRV_BASE_W);
            pnr_set_lw_units(&newdev->rc, 1);
            newdev->window = SDL_CreateWindow(
                "PGPLOT /SDL",
                SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                w, h, SDL_WINDOW_SHOWN | SDL_WINDOW_RESIZABLE);
        }
        if (!newdev->window) {
            free(newdev);
            grwarn_("SDL_CreateWindow failed", 23);
            rbuf[1] = 0.0f;
            return;
        }
        /* Smooth resampling when the window is resized: the texture is
         * stretched, so ask for the best available filter (Lanczos-like
         * anisotropic filtering where the backend offers it). */
        SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "best");
        newdev->renderer = SDL_CreateRenderer(
            newdev->window, -1, SDL_RENDERER_ACCELERATED |
                                SDL_RENDERER_PRESENTVSYNC);
        if (!newdev->renderer)
            newdev->renderer = SDL_CreateRenderer(
                newdev->window, -1, SDL_RENDERER_SOFTWARE);
        if (!newdev->renderer) {
            SDL_DestroyWindow(newdev->window);
            free(newdev);
            grwarn_("SDL_CreateRenderer failed", 26);
            rbuf[1] = 0.0f;
            return;
        }
        /* Map the window with real content from the start: an unmapped-
         * content gap between CreateWindow (opcode 9) and the first
         * begin-picture present (opcode 11) lets the window manager
         * latch onto an undefined frame and never refresh it again
         * (observed with kwin + NVIDIA: the window then shows stale
         * garbage for its whole life). Raise + clear + present now. */
        SDL_RaiseWindow(newdev->window);
        SDL_SetRenderDrawColor(newdev->renderer, 0, 0, 0, 255);
        SDL_RenderClear(newdev->renderer);
        SDL_RenderPresent(newdev->renderer);
        sdl_devs[devnum] = newdev;
        sdl_active = devnum;
        rbuf[0] = (float)devnum;
        rbuf[1] = 1.0f;
        *nbuf = 2;
        return;
    }

    case 10: /* Close workstation */
        if (!dev) return;
        /* The X11 driver keeps its window alive through the external
         * pgxwin_server; with a single-process SDL driver the closest
         * equivalent is to hold the final frame until the user
         * dismisses the window (close button, Esc, Enter or Q).
         * PGPLOT_SDL_HOLD=0 disables the wait (useful for scripts). */
        if (dev->texture && dev->window) {
            if (sdl_hold < 0) {
                int hl;
                char tmp[16];
                grgenv_("SDL_HOLD", tmp, &hl, 8, (int)sizeof(tmp));
                sdl_hold = !(hl > 0 &&
                             (strncmp(tmp, "0", 1) == 0 ||
                              strncasecmp(tmp, "no", 2) == 0));
            }
            if (sdl_hold) {
                SDL_Event event;
                int done = 0;
                sdl_present(dev);
                fprintf(stderr,
                        "PGPLOT /SDL: close the window or press Esc "
                        "to exit (PGPLOT_SDL_HOLD=0 to skip this wait)\n");
                while (!done) {
                    if (SDL_WaitEventTimeout(&event, 100)) {
                        switch (event.type) {
                        case SDL_QUIT:
                        case SDL_WINDOWEVENT:
                            if (event.type == SDL_QUIT ||
                                event.window.event ==
                                    SDL_WINDOWEVENT_CLOSE)
                                done = 1;
                            else if (event.window.event ==
                                     SDL_WINDOWEVENT_EXPOSED)
                                sdl_present(dev);
                            break;
                        case SDL_KEYDOWN:
                            switch (event.key.keysym.sym) {
                            case SDLK_ESCAPE:
                            case SDLK_RETURN:
                            case SDLK_KP_ENTER:
                            case SDLK_q:
                                done = 1;
                                break;
                            default:
                                break;
                            }
                            break;
                        default:
                            break;
                        }
                    }
                }
            }
        }
        if (dev->texture) SDL_DestroyTexture(dev->texture);
        if (dev->renderer) SDL_DestroyRenderer(dev->renderer);
        if (dev->window) SDL_DestroyWindow(dev->window);
        pnr_free(&dev->rc);
        free(dev->stage);
        free(dev->scaled);
        free(dev);
        sdl_devs[sdl_active] = NULL;
        sdl_active = -1;
        return;

    case 11: { /* Begin picture */
        int w = nintf_(rbuf[0]) + 1;
        int h = nintf_(rbuf[1]) + 1;
        if (!dev) return;
        if (dev->texture) SDL_DestroyTexture(dev->texture);
        dev->texture = NULL;
        dev->tex_w = dev->tex_h = 0;
        free(dev->stage);
        dev->stage = NULL;
        free(dev->scaled);
        dev->scaled = NULL;
        dev->scaled_w = dev->scaled_h = 0;
        pnr_set_lw_units(&dev->rc, 1);
        if (!pnr_set_size(&dev->rc, w, h)) return;
        dev->npages++;
        dev->needs_present = 0;
        /* Fill with background colour (CI 0) and present immediately:
         * the window must never be visible without content (kwin). */
        sdl_present(dev);
        return;
    }

    case 12: /* Draw line */
        if (!dev || !dev->rc.px) return;
        pnr_stroke(&dev->rc, rbuf[0], rbuf[1], rbuf[2], rbuf[3]);
        dev->needs_present = 1;
        return;

    case 13: /* Draw dot */
        if (!dev || !dev->rc.px) return;
        pnr_dot(&dev->rc, rbuf[0], rbuf[1]);
        dev->needs_present = 1;
        return;

    case 14: /* End picture */
        if (!dev) return;
        if (dev->needs_present)
            sdl_present(dev);
        return;

    case 15: /* Set color index */
        if (!dev) return;
        pnr_set_index(&dev->rc, nintf_(rbuf[0]));
        return;

    case 16: /* Flush */
        if (!dev) return;
        if (dev->needs_present)
            sdl_present(dev);
        /* Pump events so window doesn't freeze */
        {
            SDL_Event event;
            while (SDL_PollEvent(&event)) {
                if (event.type == SDL_QUIT)
                    exit(0);
            }
        }
        return;

    case 17: { /* Read cursor */
        SDL_Event event;
        int done = 0;
        float wx = rbuf[0], wy = rbuf[1];
        float xscale, yscale, xoff, yoff;
        if (!dev || !dev->window) { *nbuf = 0; return; }
        /* Present current state */
        sdl_present(dev);
        /* Device coords → window pixel mapping */
        xscale = (float)dev->rc.w / (float)rbuf[4];
        yscale = (float)dev->rc.h / (float)rbuf[5];
        xoff = 0.0f;
        yoff = 0.0f;
        *chr = ' ';
        *nbuf = 1;
        while (!done) {
            while (SDL_PollEvent(&event)) {
                switch (event.type) {
                case SDL_QUIT:
                    exit(0);
                case SDL_MOUSEBUTTONDOWN:
                case SDL_MOUSEBUTTONUP:
                    done = 1;
                    break;
                case SDL_KEYDOWN:
                    *chr = (char)event.key.keysym.sym;
                    if (*chr >= 32 && *chr <= 126)
                        done = 1;
                    else if (event.key.keysym.sym == SDLK_RETURN ||
                             event.key.keysym.sym == SDLK_KP_ENTER) {
                        *chr = '\r';
                        done = 1;
                    }
                    break;
                case SDL_MOUSEMOTION:
                    wx = (float)event.motion.x / xscale;
                    wy = (float)(dev->rc.h - event.motion.y) / yscale;
                    rbuf[0] = wx;
                    rbuf[1] = wy;
                    break;
                }
            }
            if (!done)
                SDL_Delay(10);
        }
        *nbuf = 1;
        return;
    }

    case 18: /* Erase alpha: no-op */
    case 19: /* Set line style: not implemented */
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
            dev->needs_present = 1;
        }
        return;

    case 21: /* Set color representation */
        if (!dev) return;
        pnr_set_crep(&dev->rc, nintf_(rbuf[0]), rbuf[1], rbuf[2], rbuf[3]);
        return;

    case 22: /* Set line width */
        if (!dev) return;
        pnr_set_lw_units(&dev->rc, nintf_(rbuf[0]));
        return;

    case 23: /* Escape */
        return;

    case 24: /* Rectangle fill */
        if (!dev || !dev->rc.px) return;
        pnr_fill_rect(&dev->rc, rbuf[0], rbuf[1], rbuf[2], rbuf[3]);
        dev->needs_present = 1;
        return;

    case 26: /* Line of pixels */
        if (!dev || !dev->rc.px) return;
        {
            int x = (int)rbuf[0], y = (int)rbuf[1];
            for (i = 0; i < *nbuf - 2; i++)
                pnr_put_pixel(&dev->rc, x + i, y, (int)rbuf[i + 2]);
        }
        dev->needs_present = 1;
        return;

    case 28: /* Marker */
        /* Use software markers (grmker) -- no hardware marker needed */
        return;

#ifdef PN_HAVE_FREETYPE
    case 31: { /* Native text: draw one glyph, return its advance */
        float adv;
        if (!dev || !dev->rc.px) { *nbuf = 0; return; }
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

    case 29: /* Query color representation */
        if (!dev) { *nbuf = 0; return; }
        {
            int ci = nintf_(rbuf[0]);
            if (ci < 0 || ci >= SDL_DRV_NCOLORS) ci = 1;
            rbuf[1] = dev->rc.ctable[ci * 3 + 0] / 255.0f;
            rbuf[2] = dev->rc.ctable[ci * 3 + 1] / 255.0f;
            rbuf[3] = dev->rc.ctable[ci * 3 + 2] / 255.0f;
            *nbuf = 4;
        }
        return;

    case 30: /* Scroll rectangle: shift pixels inside the engine
             * buffer (row 0 at the bottom; direct row indices). */
        if (!dev || !dev->rc.px) return;
        {
            int dx = (int)rbuf[4], dy = (int)rbuf[5];
            int x1 = (int)rbuf[0], y1 = (int)rbuf[1];
            int x2 = (int)rbuf[2], y2 = (int)rbuf[3];
            int w = x2 - x1 + 1, h = y2 - y1 + 1;
            unsigned char *tmp = malloc((size_t)w * (size_t)h * 4);
            if (!tmp) return;
            for (int yy = 0; yy < h; yy++)
                memcpy(tmp + (size_t)yy * w * 4,
                       &dev->rc.px[(size_t)(y1 + yy) * dev->rc.w * 4 +
                                   (size_t)x1 * 4],
                       (size_t)w * 4);
            for (int yy = 0; yy < h; yy++) {
                int ty = y1 + yy + dy;
                int tx = x1 + dx;
                if (ty >= 0 && ty < dev->rc.h && tx >= 0 &&
                    tx + w <= dev->rc.w)
                    memcpy(&dev->rc.px[(size_t)ty * dev->rc.w * 4 +
                                       (size_t)tx * 4],
                           tmp + (size_t)yy * w * 4, (size_t)w * 4);
            }
            free(tmp);
            dev->needs_present = 1;
        }
        return;

    default:
        *nbuf = -1;
        return;
    }
}
