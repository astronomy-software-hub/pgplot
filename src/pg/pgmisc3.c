/* pgmisc3.c -- PGRNGE, PGQCOL, PGCURS, PGBAND, PGLCUR, PGOLIN, PGNCUR
 * (ports; interactive routines return "no cursor" on non-interactive
 * devices — full support is a P6 item). */
#include "pgprot.h"
#include "pgstr.h"

#include <string.h>

/* ---- PGRNGE: nice range from two data values ---- */
void pgrnge_(const float *x1, const float *x2,
             float *xlo, float *xhi)
{
    *xlo = *x1 - 0.1f * (*x2 - *x1);
    *xhi = *x2 + 0.1f * (*x2 - *x1);
    if (*xlo < 0.0f && *x1 >= 0.0f)
        *xlo = 0.0f;
    if (*xhi > 0.0f && *x2 <= 0.0f)
        *xhi = 0.0f;
}

/* ---- PGQCOL ---- */
void pgqcol_(int *ci1, int *ci2)
{
    grqcol_(ci1, ci2);
}

/* ---- PGBAND: cursor with rubber band (stub for non-interactive) ---- */
int pgband_(const int *mode, const int *posn, const float *xref,
            const float *yref, float *x, float *y, char *ch,
            int ch_len)
{
    (void)mode; (void)posn; (void)xref; (void)yref; (void)x; (void)y;
    if (pgnoto_("PGBAND", 6)) {
        memset(ch, 0, (size_t)ch_len);
        return 0;
    }
    /* Non-interactive device: return degenerate result */
    memset(ch, 0, (size_t)ch_len);
    return 0;
}

/* ---- PGCURS ---- */
int pgcurs_(float *x, float *y, char *ch, int ch_len)
{
    if (pgnoto_("PGCURS", 6)) {
        memset(ch, 0, (size_t)ch_len);
        return 0;
    }
    return pgband_((const int[]){0}, (const int[]){1},
                   (const float[]){0.0f}, (const float[]){0.0f},
                   x, y, ch, ch_len);
}

/* ---- PGLCUR: polyline cursor input (stub) ---- */
int pglcur_(const int *n, const float *x, const float *y, int *npt,
            int ch_len)
{
    (void)n; (void)x; (void)y; (void)ch_len;
    if (pgnoto_("PGLCUR", 6)) {
        *npt = 0;
        return 0;
    }
    *npt = 0;
    return 0;
}

/* ---- PGOLIN: marked polyline cursor input (stub) ---- */
int pgolin_(const int *n, const float *x, const float *y, int *npt,
            int ch_len)
{
    (void)n; (void)x; (void)y; (void)ch_len;
    if (pgnoto_("PGOLIN", 6)) {
        *npt = 0;
        return 0;
    }
    *npt = 0;
    return 0;
}

/* ---- PGNCUR: marked point cursor input (stub) ---- */
int pgncur_(const int *n, const float *x, const float *y, int *npt,
            int ch_len)
{
    (void)n; (void)x; (void)y; (void)ch_len;
    if (pgnoto_("PGNCUR", 6)) {
        *npt = 0;
        return 0;
    }
    *npt = 0;
    return 0;
}
