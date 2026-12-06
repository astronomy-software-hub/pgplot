/* grlen.c -- length of text string (port of src/grlen.f).
 * NOTE: the original uses 0.6 (not 0.75) for the super/subscript scale
 * here -- an inconsistency with grtext.f that we preserve. */
#include "pgprot.h"

#include <math.h>

void grlen_(const char *string, float *d, int string_len)
{
    int xygrid[300];
    int list[256];
    float factor, cosa, dx, ratio, fntbas, fntfac;
    int i, ifntlv, lx, nlist;

    *d = 0.0f;
    if (string_len <= 0)
        return;
    factor = GRCFAC(GRCIDE) / 2.5f;
    ratio = GRPXPI(GRCIDE) / GRPYPI(GRCIDE);
    cosa = factor;
    fntbas = 0.0f;
    fntfac = 1.0f;
    ifntlv = 0;
    grsyds_(list, &nlist, string, &GRCFNT(GRCIDE), string_len);
    for (i = 1; i <= nlist; i++) {
        if (list[i - 1] < 0) {
            if (list[i - 1] == -1) {
                ifntlv++;
                fntbas += 16.0f * fntfac;
                fntfac = powf(0.6f, (float)(ifntlv < 0 ? -ifntlv : ifntlv));
            } else if (list[i - 1] == -2) {
                ifntlv--;
                fntfac = powf(0.6f, (float)(ifntlv < 0 ? -ifntlv : ifntlv));
                fntbas -= 16.0f * fntfac;
            }
            continue;
        }
        grsyxd_(&list[i - 1], xygrid, &(int){0});
        lx = xygrid[4] - xygrid[3];
        dx = cosa * lx * ratio;
        *d += dx * fntfac;
    }
}
