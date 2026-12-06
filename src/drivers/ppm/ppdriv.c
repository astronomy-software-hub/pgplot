/* ppdriv.c -- PGPLOT PPM (Portable Pixel Map, P6) driver.
 * Port of drivers/ppdriv.f.in.
 *
 * Devices: /PPM (landscape, default 850x680) and /VPPM (portrait).
 * Default file pgplot.ppm; a '#' in the device name is replaced by the
 * page number; later pages otherwise become name_N (via the 'pgplot#'
 * fallback when the name has no '#').
 * Environment: PGPLOT_PPM_WIDTH / PGPLOT_PPM_HEIGHT (pixels, >= 8).
 * Nominal resolution 85 pixels/inch. Colour indices 0..255 accepted;
 * palette changes affect subsequently drawn pixels only.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#include "pgprot.h"
#include "pgstr.h"

#define PP_DWD 850
#define PP_DHT 680
#define PP_MAXCOLORS 256

static const char *pp_ltype =
    "PPM   (Portable Pixel Map file, landscape orientation)";
static const char *pp_ptype =
    "VPPM  (Portable Pixel Map file, portrait orientation)";
static const char *pp_defnam = "pgplot.ppm";

static FILE *pp_unit;
static int   pp_ic, pp_cval;
static int   pp_ctable[PP_MAXCOLORS][3];
static int   pp_bx, pp_by;
static int  *pp_pixmap;         /* RGB packed: r + 256*(g + 256*b) */
static int   pp_npict;
static int   pp_state;
static char  pp_filenm[128];
static int   pp_filenmlen;
static int   pp_first = 1;

static void pp_init(void)
{
    static const int cdeflt[16][3] = {
        {   0,   0,   0 }, { 255, 255, 255 }, { 255,   0,   0 },
        {   0, 255,   0 }, {   0,   0, 255 }, {   0, 255, 255 },
        { 255,   0, 255 }, { 255, 255,   0 }, { 255, 128,   0 },
        { 128, 255,   0 }, {   0, 255, 128 }, {   0, 128, 255 },
        { 128,   0, 255 }, { 255,   0, 128 }, {  85,  85,  85 },
        { 170, 170, 170 }
    };
    int i;
    if (!pp_first)
        return;
    pp_first = 0;
    for (i = 0; i < 16; i++) {
        pp_ctable[i][0] = cdeflt[i][0];
        pp_ctable[i][1] = cdeflt[i][1];
        pp_ctable[i][2] = cdeflt[i][2];
    }
    for (i = 16; i < PP_MAXCOLORS; i++)
        pp_ctable[i][0] = pp_ctable[i][1] = pp_ctable[i][2] = 128;
}

/* Name for page NP: '#' -> page number; otherwise "_N" appended;
 * otherwise the default pgplot#.ppm. */
static void pp_page_name(int np, char *out, int outsz)
{
    const char *hash = strchr(pp_filenm, '#');
    char base[160];
    int n;

    if (hash != NULL) {
        int pre = (int)(hash - pp_filenm);
        n = snprintf(out, (size_t)outsz, "%.*s%d%s", pre, pp_filenm, np,
                     hash + 1);
    } else if (np == 1) {
        snprintf(out, (size_t)outsz, "%.*s", pp_filenmlen, pp_filenm);
        return;
    } else if (pp_filenmlen + 2 <= (int)sizeof(pp_filenm)) {
        n = snprintf(out, (size_t)outsz, "%.*s_%d", pp_filenmlen,
                     pp_filenm, np);
    } else {
        n = snprintf(out, (size_t)outsz, "pgplot%d.ppm", np);
    }
    (void)base;
    (void)n;
    {
        char msg[200];
        int ml = snprintf(msg, sizeof(msg),
                          "Writing new PPM image as: %s", out);
        grwarn_(msg, ml);
    }
}

/* Straight line, integer pixels (port of GRPP01). */
static void pp_line(int x0, int y0, int x1, int y1, int ic)
{
    int ix, iy, is;
    float d;

    if (pp_pixmap == NULL)
        return;
    if (x0 == x1 && y0 == y1) {
        if (x0 >= 1 && x0 <= pp_bx && y0 >= 1 && y0 <= pp_by)
            pp_pixmap[(y0 - 1) * pp_bx + (x0 - 1)] = ic;
    } else if (abs(y1 - y0) > abs(x1 - x0)) {
        d = (float)(x1 - x0) / (float)(y1 - y0);
        is = y1 < y0 ? -1 : 1;
        for (iy = y0; is > 0 ? iy <= y1 : iy >= y1; iy += is) {
            ix = nintf_((float)x0 + (float)(iy - y0) * d);
            if (ix >= 1 && ix <= pp_bx && iy >= 1 && iy <= pp_by)
                pp_pixmap[(iy - 1) * pp_bx + (ix - 1)] = ic;
        }
    } else {
        d = (float)(y1 - y0) / (float)(x1 - x0);
        is = x1 < x0 ? -1 : 1;
        for (ix = x0; is > 0 ? ix <= x1 : ix >= x1; ix += is) {
            iy = nintf_((float)y0 + (float)(ix - x0) * d);
            if (ix >= 1 && ix <= pp_bx && iy >= 1 && iy <= pp_by)
                pp_pixmap[(iy - 1) * pp_bx + (ix - 1)] = ic;
        }
    }
}

/* Rectangle fill (port of GRPP03). Coordinates 1-based inclusive. */
static void pp_fill(int x0, int y0, int x1, int y1, int ic)
{
    int ix, iy;
    if (pp_pixmap == NULL)
        return;
    for (iy = y0; iy <= y1; iy++) {
        for (ix = x0; ix <= x1; ix++) {
            if (ix >= 1 && ix <= pp_bx && iy >= 1 && iy <= pp_by)
                pp_pixmap[(iy - 1) * pp_bx + (ix - 1)] = ic;
        }
    }
}

/* Write the P6 file header + pixel data, then close the unit. */
static int pp_write_image(void)
{
    char head[160];
    int i, n;
    unsigned char *row;
    int bad = 0;

    {
        char user[64];
        int ul;
        char date[64];
        int dl;
        gruser_(user, &ul, (int)sizeof(user));
        ul = grtrim_(user, (int)sizeof(user));
        grdate_(date, &dl, (int)sizeof(date));
        dl = grtrim_(date, (int)sizeof(date));
        n = snprintf(head, sizeof(head),
                     "P6 # PGPLOT PPM image %.*s %.*s\n%5d %5d\n%3d\n",
                     ul, user, dl, date, pp_bx, pp_by, 255);
    }
    if (fwrite(head, 1, (size_t)n, pp_unit) != (size_t)n)
        bad = 1;
    row = malloc((size_t)pp_bx * 3);
    if (row == NULL)
        return 0;
    for (i = 0; i < pp_by && !bad; i++) {
        int x;
        for (x = 0; x < pp_bx; x++) {
            int v = pp_pixmap[i * pp_bx + x];
            row[x * 3 + 0] = (unsigned char)(v & 0xFF);
            row[x * 3 + 1] = (unsigned char)((v >> 8) & 0xFF);
            row[x * 3 + 2] = (unsigned char)((v >> 16) & 0xFF);
        }
        if (fwrite(row, 1, (size_t)pp_bx * 3, pp_unit) !=
            (size_t)pp_bx * 3)
            bad = 1;
    }
    free(row);
    if (bad) {
        grwarn_("Failed writing PPM data", 24);
        return 0;
    }
    return 1;
}

void ppdriv_(const int *ifunc, float *rbuf, int *nbuf, char *chr,
             int *lchr, int chr_cap, const int *mode)
{
    pp_init();

    switch (*ifunc) {
    case 1:
        if (*mode == 1) {
            pgstr_assign(chr, chr_cap, pp_ltype, (int)strlen(pp_ltype));
            *lchr = (int)strlen(pp_ltype);
        } else if (*mode == 2) {
            pgstr_assign(chr, chr_cap, pp_ptype, (int)strlen(pp_ptype));
            *lchr = (int)strlen(pp_ptype);
        } else {
            grwarn_("Requested MODE not implemented in PPM driver", 42);
        }
        return;

    case 2:
        rbuf[0] = 0.0f; rbuf[1] = -1.0f;
        rbuf[2] = 0.0f; rbuf[3] = -1.0f;
        rbuf[4] = 0.0f; rbuf[5] = 255.0f;
        *nbuf = 6;
        return;

    case 3:
        rbuf[0] = 85.0f; rbuf[1] = 85.0f; rbuf[2] = 1.0f;
        *nbuf = 3;
        return;

    case 4:
        pgstr_assign(chr, chr_cap, "HNNNNRPNYN", 10);
        *lchr = 10;
        return;

    case 5:
        pgstr_assign(chr, chr_cap, pp_defnam, (int)strlen(pp_defnam));
        *lchr = (int)strlen(pp_defnam);
        return;

    case 6:
        rbuf[0] = 0.0f;
        rbuf[1] = (float)(pp_bx ? pp_bx - 1 : PP_DWD - 1);
        rbuf[2] = 0.0f;
        rbuf[3] = (float)(pp_by ? pp_by - 1 : PP_DHT - 1);
        *nbuf = 4;
        return;

    case 7:
        rbuf[0] = 1.0f;
        *nbuf = 1;
        return;

    case 8:
        return;

    case 9: { /* Open workstation */
        int userw = 0, userh = 0, lv;
        char instr[80];
        pp_state = pp_state; /* keep */
        if (pp_state == 1) {
            grwarn_("a PGPLOT PPM file is already open", 36);
            rbuf[0] = 0.0f;
            rbuf[1] = 0.0f;
            *nbuf = 2;
            return;
        }
        grgenv_("PPM_WIDTH", instr, &lv, 9, (int)sizeof(instr));
        if (lv > 0) {
            int p = 1;
            userw = grctoi_(instr, &p, lv);
        }
        grgenv_("PPM_HEIGHT", instr, &lv, 10, (int)sizeof(instr));
        if (lv > 0) {
            int p = 1;
            userh = grctoi_(instr, &p, lv);
        }
        if (*mode == 1) {
            pp_bx = PP_DWD;
            if (userw >= 8) pp_bx = userw;
            pp_by = PP_DHT;
            if (userh >= 8) pp_by = userh;
        } else {
            pp_bx = PP_DHT;
            if (userh >= 8) pp_bx = userh;
            pp_by = PP_DWD;
            if (userw >= 8) pp_by = userw;
        }
        pp_npict = 1;
        pp_filenmlen = *lchr;
        if (pp_filenmlen > (int)sizeof(pp_filenm) - 1)
            pp_filenmlen = (int)sizeof(pp_filenm) - 1;
        memcpy(pp_filenm, chr, (size_t)pp_filenmlen);
        pp_filenm[pp_filenmlen] = '\0';
        {
            char name[160];
            pp_page_name(pp_npict, name, (int)sizeof(name));
            pp_unit = fopen(name, "wb");
        }
        if (pp_unit == NULL) {
            grwarn_("Cannot open output file for PPM plot", 38);
            rbuf[0] = 0.0f;
            rbuf[1] = 0.0f;
        } else {
            rbuf[0] = 1.0f;
            rbuf[1] = 1.0f;
            pp_state = 1;
        }
        *nbuf = 2;
        return;
    }

    case 10:
        pp_state = 0;
        return;

    case 11: { /* Begin picture */
        pp_bx = nintf_(rbuf[0]) + 1;
        pp_by = nintf_(rbuf[1]) + 1;
        free(pp_pixmap);
        pp_pixmap = malloc((size_t)pp_bx * (size_t)pp_by * sizeof(int));
        if (pp_pixmap == NULL) {
            grwarn_("Failed to allocate plot buffer.", 33);
            pp_bx = 0;
            pp_by = 0;
        } else {
            pp_fill(1, 1, pp_bx, pp_by, 0);
        }
        if (pp_npict > 1) {
            char name[160];
            pp_page_name(pp_npict, name, (int)sizeof(name));
            pp_unit = fopen(name, "wb");
            if (pp_unit == NULL)
                grwarn_("Cannot open output file for PPM plot", 38);
        }
        return;
    }

    case 12: /* Draw line */
        pp_line(nintf_(rbuf[0]) + 1, pp_by - nintf_(rbuf[1]),
                nintf_(rbuf[2]) + 1, pp_by - nintf_(rbuf[3]), pp_cval);
        return;

    case 13: { /* Draw dot */
        int x = nintf_(rbuf[0]) + 1;
        int y = pp_by - nintf_(rbuf[1]);
        pp_line(x, y, x, y, pp_cval);
        return;
    }

    case 14: /* End picture */
        if (pp_pixmap != NULL) {
            if (pp_unit != NULL && pp_write_image()) {
                fclose(pp_unit);
                pp_unit = NULL;
            }
            pp_npict++;
            free(pp_pixmap);
            pp_pixmap = NULL;
        }
        return;

    case 15:
        pp_ic = nintf_(rbuf[0]);
        if (pp_ic < 0 || pp_ic > 255)
            pp_ic = 1;
        pp_cval = pp_ctable[pp_ic][0] +
                  256 * (pp_ctable[pp_ic][1] +
                         256 * pp_ctable[pp_ic][2]);
        return;

    case 16:
        return;

    case 17:
        goto unimplemented;

    case 18:
        return;

    case 19:
        goto unimplemented;

    case 20:
        goto unimplemented;

    case 21: { /* Set color representation */
        int i = nintf_(rbuf[0]);
        if (i >= 0 && i <= 255) {
            pp_ctable[i][0] = nintf_(rbuf[1] * 255.0f);
            pp_ctable[i][1] = nintf_(rbuf[2] * 255.0f);
            pp_ctable[i][2] = nintf_(rbuf[3] * 255.0f);
        }
        return;
    }

    case 22:
        goto unimplemented;

    case 23:
        return;

    case 24: { /* Rectangle fill */
        pp_fill(nintf_(rbuf[0]) + 1, pp_by - nintf_(rbuf[3]),
                nintf_(rbuf[2]) + 1, pp_by - nintf_(rbuf[1]), pp_cval);
        return;
    }

    case 25:
        return;

    case 26: { /* Line of pixels */
        int i0 = nintf_(rbuf[0]) + 1;
        int j = pp_by - nintf_(rbuf[1]);
        int n;
        for (n = 2; n < *nbuf; n++) {
            int ic = nintf_(rbuf[n]);
            if (ic < 0 || ic > 255)
                ic = 1;
            if (pp_pixmap != NULL) {
                int x = i0 + (n - 2);
                if (x >= 1 && x <= pp_bx && j >= 1 && j <= pp_by)
                    pp_pixmap[(j - 1) * pp_bx + (x - 1)] =
                        pp_ctable[ic][0] +
                        256 * (pp_ctable[ic][1] +
                               256 * pp_ctable[ic][2]);
            }
        }
        return;
    }

    case 27:
        return;

    case 28:
        return;

    case 29: { /* Query color representation */
        int i = nintf_(rbuf[0]);
        if (i < 0 || i > 255)
            i = 1;
        rbuf[1] = pp_ctable[i][0] / 255.0f;
        rbuf[2] = pp_ctable[i][1] / 255.0f;
        rbuf[3] = pp_ctable[i][2] / 255.0f;
        *nbuf = 4;
        return;
    }

    default:
        break;
    }

unimplemented:
    {
        char msg[60];
        int ml = snprintf(msg, sizeof(msg),
                          "Unimplemented function in PPM device driver: %d",
                          *ifunc);
        grwarn_(msg, ml);
        *nbuf = -1;
    }
}
