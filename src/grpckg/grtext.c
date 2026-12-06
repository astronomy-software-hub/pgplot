/* grtext.c -- draw text with the Hershey strokes
 * (port of src/grtext.f). */
#include "pgprot.h"
#include "pgstr.h"
#include "pgsys.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

void grtext_(const int *center, const float *orient, const int *absxy,
             const float *x0, const float *y0, const char *string,
             int string_len)
{
    int xygrid[300];
    int list[256];
    float angle, factor, fntbas, fntfac, cosa, sina, dx, dy, xorg, yorg;
    float xcur, ycur, ratio, rlx, rly;
    float xmin, xmax, ymin, ymax;
    float rbuf[6];
    int i, ifntlv, nlist, lx, ly, k, lxlast, lylast;
    int slen, lstyle, vtext;
    char devtyp[14];
    int devint;
    char stemp[258];

    (void)center;

    if (string_len <= 0)
        return;
    if (GRCIDE < 1) {
        grwarn_("GRTEXT - no graphics device is active.", 38);
        return;
    }
    grqls_(&lstyle);
    {
        const int one = 1;
        grsls_(&one);
    }

    vtext = 0;
    grqtyp_(devtyp, &devint, (int)sizeof(devtyp));
    if (pgstr_eq(devtyp, (int)sizeof(devtyp), "PS", 2) ||
        pgstr_eq(devtyp, (int)sizeof(devtyp), "VPS", 3) ||
        pgstr_eq(devtyp, (int)sizeof(devtyp), "CPS", 3) ||
        pgstr_eq(devtyp, (int)sizeof(devtyp), "VCPS", 4)) {
        int lv;
        grgenv_("PS_VERBOSE_TEXT", stemp, &lv, 15, (int)sizeof(stemp));
        vtext = lv > 0;
        if (vtext) {
            int ml;
            slen = grtrim_(string, string_len);
            ml = snprintf(stemp, sizeof(stemp), "%% Start \"%.*s\"",
                          slen, string);
            (void)ml;
            /* CALL GREXEC(GRGTYP, 23, RBUF, 0, STEMP, SLEN+10) */
            {
                int nbuf = 0, lchr = slen + 10;
                grexec_(&GRGTYP, (const int[]){23}, rbuf, &nbuf, stemp,
                        &lchr, (int)sizeof(stemp));
            }
        }
    }

    /* Save viewport; open it to include the full view surface. */
    xorg = GRXPRE(GRCIDE);
    yorg = GRYPRE(GRCIDE);
    xmin = GRXMIN(GRCIDE);
    xmax = GRXMAX(GRCIDE);
    ymin = GRYMIN(GRCIDE);
    ymax = GRYMAX(GRCIDE);
    grarea_(&GRCIDE, (const float[]){0.0f}, (const float[]){0.0f},
            (const float[]){0.0f}, (const float[]){0.0f});

    angle = *orient * (float)(3.14159265359 / 180.0);
    factor = GRCFAC(GRCIDE) / 2.5f;
    ratio = GRPXPI(GRCIDE) / GRPYPI(GRCIDE);
    cosa = factor * cosf(angle);
    sina = factor * sinf(angle);
    grtxy0_(absxy, x0, y0, &xorg, &yorg);
    fntbas = 0.0f;
    fntfac = 1.0f;
    ifntlv = 0;
    dx = 0.0f;
    dy = 0.0f;

    {
        int n = string_len < 256 ? string_len : 256;
        grsyds_(list, &nlist, string, &GRCFNT(GRCIDE), n);
    }

    for (i = 1; i <= nlist; i++) {
        if (list[i - 1] < 0) {
            if (list[i - 1] == -1) {
                ifntlv++;
                fntbas += 16.0f * fntfac;
                fntfac = powf(0.75f, (float)(ifntlv < 0 ? -ifntlv : ifntlv));
            } else if (list[i - 1] == -2) {
                ifntlv--;
                fntfac = powf(0.75f, (float)(ifntlv < 0 ? -ifntlv : ifntlv));
                fntbas -= 16.0f * fntfac;
            } else if (list[i - 1] == -3) {
                xorg -= dx * fntfac;
                yorg -= dy * fntfac;
            }
            continue;
        }
        grsyxd_(&list[i - 1], xygrid, &(int){0});
        {
            int visble = 0;
            lx = xygrid[4] - xygrid[3];
            dx = cosa * lx * ratio;
            dy = sina * lx;
            k = 4;
            lxlast = -64;
            lylast = -64;
            for (;;) {
                k += 2;
                lx = xygrid[k - 1];
                ly = xygrid[k];
                if (ly == -64)
                    break;
                if (lx == -64) {
                    visble = 0;
                } else {
                    rlx = (float)(lx - xygrid[3]) * fntfac;
                    rly = (float)(ly - xygrid[1]) * fntfac + fntbas;
                    if (lx != lxlast || ly != lylast) {
                        xcur = xorg + (cosa * rlx - sina * rly) * ratio;
                        ycur = yorg + (sina * rlx + cosa * rly);
                        if (visble) {
                            grlin0_(&xcur, &ycur);
                        } else {
                            GRXPRE(GRCIDE) = xcur;
                            GRYPRE(GRCIDE) = ycur;
                        }
                    }
                    visble = 1;
                    lxlast = lx;
                    lylast = ly;
                }
            }
        }
        xorg += dx * fntfac;
        yorg += dy * fntfac;
    }

    GRXPRE(GRCIDE) = xorg;
    GRYPRE(GRCIDE) = yorg;

    if (vtext) {
        int ml = snprintf(stemp, sizeof(stemp), "%% End \"%.*s\"",
                          slen, string);
        (void)ml;
        {
            int nbuf = 0, lchr = slen + 8;
            grexec_(&GRGTYP, (const int[]){23}, rbuf, &nbuf, stemp,
                    &lchr, (int)sizeof(stemp));
        }
    }

    GRXMIN(GRCIDE) = xmin;
    GRXMAX(GRCIDE) = xmax;
    GRYMIN(GRCIDE) = ymin;
    GRYMAX(GRCIDE) = ymax;
    grsls_(&lstyle);
}
