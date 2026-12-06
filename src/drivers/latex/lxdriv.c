/* lxdriv.c -- PGPLOT LaTeX driver (picture environment).
 * Port of drivers/lxdriv.f.
 *
 * Device: /LATEX, default file pgplot.tex. Emits \put/\line/\multiput
 * picture primitives with a 0.25pt unit length; text is not drawn (the
 * LaTeX driver in original PGPLOT rasterises nothing either -- glyphs
 * are Hershey strokes, drawn as lines through opcode 12/13).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#include "pgprot.h"
#include "pgstr.h"

static const char *lx_devnam = "LATEX (LaTeX picture environment)";

static FILE *lx_lun;
static int lx_bx, lx_by;
static int lx_state;
static int lx_first = 1;

void lxdriv_(const int *ifunc, float *rbuf, int *nbuf, char *chr,
             int *lchr, int chr_cap, const int *mode)
{
    (void)chr_cap;
    if (lx_first)
        lx_first = 0;

    switch (*ifunc) {
    case 1:
        pgstr_assign(chr, chr_cap, lx_devnam, (int)strlen(lx_devnam));
        *lchr = (int)strlen(lx_devnam);
        return;

    case 2:
        rbuf[0] = 0.0f; rbuf[1] = 32767.0f;
        rbuf[2] = 0.0f; rbuf[3] = 32767.0f;
        rbuf[4] = 0.0f; rbuf[5] = 1.0f;
        *nbuf = 6;
        return;

    case 3:
        rbuf[0] = 72.0f / 0.25f;
        rbuf[1] = 72.0f / 0.25f;
        rbuf[2] = 1.0f;
        *nbuf = 3;
        return;

    case 4:
        pgstr_assign(chr, chr_cap, "HNNNNNNNNN", 10);
        *lchr = 10;
        return;

    case 5:
        pgstr_assign(chr, chr_cap, "pgplot.tex", 10);
        *lchr = 10;
        return;

    case 6:
        rbuf[0] = 0.0f;
        rbuf[1] = (float)lx_bx;
        rbuf[2] = 0.0f;
        rbuf[3] = (float)lx_by;
        *nbuf = 4;
        return;

    case 7:
        rbuf[0] = 1.0f;
        *nbuf = 1;
        return;

    case 8:
        return;

    case 9: { /* Open workstation */
        char name[256];
        int n = *lchr;
        if (lx_state == 1) {
            grwarn_("a PGPLOT LaTeX file is already open", 38);
            rbuf[0] = 0.0f;
            rbuf[1] = 0.0f;
            *nbuf = 2;
            return;
        }
        if (n > (int)sizeof(name) - 1)
            n = (int)sizeof(name) - 1;
        memcpy(name, chr, (size_t)n);
        name[n] = '\0';
        lx_lun = fopen(name, "w");
        if (lx_lun == NULL) {
            char msg[300];
            int ml = snprintf(msg, sizeof(msg),
                              "Cannot open output file for LaTeX picture: %.*s",
                              n, chr);
            grwarn_(msg, ml);
            rbuf[0] = 0.0f;
            rbuf[1] = 0.0f;
        } else {
            rbuf[0] = 9.0f;
            rbuf[1] = 1.0f;
            lx_state = 1;
            lx_bx = 1728;
            lx_by = 1728;
        }
        *nbuf = 2;
        return;
    }

    case 10:
        if (lx_lun != NULL) {
            fclose(lx_lun);
            lx_lun = NULL;
        }
        lx_state = 0;
        return;

    case 11: /* Begin picture */
        lx_bx = nintf_(rbuf[0]);
        lx_by = nintf_(rbuf[1]);
        if (lx_lun == NULL)
            return;
        fprintf(lx_lun, "\\setlength{\\unitlength}{0.25pt}\n");
        fprintf(lx_lun, "\\linethickness{1pt}\n");
        fprintf(lx_lun, "\\begin{picture}(%6d,%6d)(0,0)\n",
                lx_bx, lx_by);
        return;

    case 12: { /* Draw line */
        int x1 = nintf_(rbuf[0]);
        int y1 = nintf_(rbuf[1]);
        int x2 = nintf_(rbuf[2]);
        int y2 = nintf_(rbuf[3]);
        if (lx_lun == NULL)
            return;
        if (x2 == x1) {
            int length = abs(y2 - y1);
            int isign = length != 0 ? (y2 - y1) / length : 1;
            fprintf(lx_lun, "\\put(%4d,%4d){\\line(0,%4d){%4d}}\n",
                    x1, y1, isign, length);
            return;
        }
        if (y2 == y1) {
            int length = abs(x2 - x1);
            int isign = length != 0 ? (x2 - x1) / length : 1;
            fprintf(lx_lun, "\\put(%4d,%4d){\\line(%4d,0){%4d}}\n",
                    x1, y1, isign, length);
            return;
        }
        {
            float slope = (float)(y2 - y1) / (float)(x2 - x1);
            int incr = x2 < x1 ? -1 : 1;
            int ninc = abs(x2 - x1);
            float delx = (float)incr;
            float dely = slope * (float)incr;
            if (ninc < 1)
                ninc = 1;
            while (fabsf(dely) > 1.0f) {
                ninc *= 2;
                delx /= 2.0f;
                dely = slope * delx;
            }
            fprintf(lx_lun,
                    "\\multiput(%4d,%4d)(%8.3f,%8.3f){%4d}{\\circle*{1}}\n",
                    x1, y1, delx, dely, ninc);
        }
        return;
    }

    case 13: { /* Draw dot */
        int i = nintf_(rbuf[0]);
        int j = nintf_(rbuf[1]);
        if (lx_lun != NULL)
            fprintf(lx_lun, "\\put(%4d,%4d){\\circle*{1}}\n", i, j);
        return;
    }

    case 14: /* End picture */
        if (lx_lun != NULL)
            fprintf(lx_lun, "\\end{picture}\n");
        return;

    default:
        *nbuf = -1;
        return;
    }
}
