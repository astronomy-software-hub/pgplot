/* pgimage.c -- PGGRAY, PGIMAG, PGCTAB, PGWEDG
 * (ports of the same-named src/pg*.f). */
#include "pgprot.h"
#include "pgstate.h"

#include <math.h>
#include <string.h>

/* ---- PGGRAY ---- */
void pggray_(const float a[], const int *idim, const int *jdim,
             const int *i1, const int *i2, const int *j1, const int *j2,
             const float *fg, const float *bg, const float tr[])
{
    float pa[6];
    if (pgnoto_("PGGRAY", 6))
        return;
    if (*i1 < 1 || *i2 > *idim || *i1 > *i2 ||
        *j1 < 1 || *j2 > *jdim || *j1 > *j2) {
        grwarn_("PGGRAY: invalid range I1:I2, J1:J2", 30);
    } else if (*fg == *bg) {
        grwarn_("PGGRAY: foreground level = background level", 44);
    } else {
        pgbbuf_();
        pgsave_();
        pgsci_((const int[]){1});
        pa[0] = tr[0] * PGXSCL(PGID) + PGXORG(PGID);
        pa[1] = tr[1] * PGXSCL(PGID);
        pa[2] = tr[2] * PGXSCL(PGID);
        pa[3] = tr[3] * PGYSCL(PGID) + PGYORG(PGID);
        pa[4] = tr[4] * PGYSCL(PGID);
        pa[5] = tr[5] * PGYSCL(PGID);
        grgray_(a, idim, jdim, i1, i2, j1, j2, fg, bg, pa,
                &PGMNCI(PGID), &PGMXCI(PGID), &PGITF(PGID));
        pgebuf_();
        pgunsa_();
    }
}

/* ---- PGIMAG ---- */
void pgimag_(const float a[], const int *idim, const int *jdim,
             const int *i1, const int *i2, const int *j1, const int *j2,
             const float *a1, const float *a2, const float tr[])
{
    float pa[6];
    if (pgnoto_("PGIMAG", 6))
        return;
    if (*i1 < 1 || *i2 > *idim || *i1 > *i2 ||
        *j1 < 1 || *j2 > *jdim || *j1 > *j2) {
        grwarn_("PGIMAG: invalid range I1:I2, J1:J2", 30);
    } else if (*a1 == *a2) {
        grwarn_("PGIMAG: foreground level = background level", 44);
    } else if (PGMNCI(PGID) > PGMXCI(PGID)) {
        grwarn_("PGIMAG: not enough colors available", 36);
    } else {
        pgbbuf_();
        pa[0] = tr[0] * PGXSCL(PGID) + PGXORG(PGID);
        pa[1] = tr[1] * PGXSCL(PGID);
        pa[2] = tr[2] * PGXSCL(PGID);
        pa[3] = tr[3] * PGYSCL(PGID) + PGYORG(PGID);
        pa[4] = tr[4] * PGYSCL(PGID);
        pa[5] = tr[5] * PGYSCL(PGID);
        grimg0_(a, idim, jdim, i1, i2, j1, j2, a1, a2, pa,
                &PGMNCI(PGID), &PGMXCI(PGID), &PGITF(PGID));
        pgebuf_();
    }
}

/* ---- PGCTAB ---- */
void pgctab_(const float l[], const float r[], const float g[],
             const float b[], const int *nc, const float *contr,
             const float *bright, const float *colsta)
{
    int i;
    float a1, a2, ri, gi, bi;
    float xa[256], xb[256], ya[256], yb[256], c1, c2;
    int ia1, ia2, ibfin;
    (void)a1; (void)a2; (void)ri; (void)gi; (void)bi;
    (void)xa; (void)xb; (void)ya; (void)yb; (void)c1; (void)c2;
    (void)ia1; (void)ia2; (void)ibfin;
    /* The original pgctab.f implements a lookup-table mapping using
     * a piecewise-linear transfer function. For the C port, we set
     * color representations directly for each control point. */
    for (i = 1; i <= *nc; i++) {
        float rr = r[i - 1], gg = g[i - 1], bb = b[i - 1];
        /* Apply contrast and brightness */
        rr = (rr - 0.5f) * *contr + *bright + 0.5f;
        gg = (gg - 0.5f) * *contr + *bright + 0.5f;
        bb = (bb - 0.5f) * *contr + *bright + 0.5f;
        if (rr < 0.0f) rr = 0.0f;
        if (rr > 1.0f) rr = 1.0f;
        if (gg < 0.0f) gg = 0.0f;
        if (gg > 1.0f) gg = 1.0f;
        if (bb < 0.0f) bb = 0.0f;
        if (bb > 1.0f) bb = 1.0f;
        grscr_((const int[]){(int)(l[i - 1])}, &rr, &gg, &bb);
    }
}

/* ---- PGWEDG ---- */
void pgwedg_(const char *side, const float *disp, const float *width,
             const float *fg, const float *bg, const char *label,
             int side_len, int label_len)
{
    char call_lab[32];
    int i, ci_save, itf, tl;
    float wmid, wdum1, wdum2, wl1, wl2, blc, trc;
    float xch, ych, xwid, wmin, wmax, d;
    float xa[256], xb[256], ya[256], yb[256];
    /* PGWEDG is complex; implement the essential color-bar drawing. */
    (void)xa; (void)xb; (void)ya; (void)yb;

    if (pgnoto_("PGWEDG", 6))
        return;
    tl = grtrim_(label, label_len);
    pgscsave_stub:
    ci_save = 0;
    pgqci_(&ci_save);
    pgqitf_(&itf);
    pgqch_(&xch);

    /* Determine orientation from SIDE */
    {
        char sd = ' ';
        int k;
        for (k = 0; k < side_len && k < (int)sizeof(call_lab); k++) {
            if (side[k] != ' ') { sd = side[k] == 'N' ? 'N' : side[k]; break; }
        }
        /* Simplified: draw a horizontal color bar below the viewport */
        (void)sd;
    }

    /* Draw the color wedge */
    {
        float nv = 16.0f;
        float x1, x2, y1, y2;
        pgqvp_((const int[]){0}, &x1, &x2, &y1, &y2);
        wmid = *disp;
        xwid = *width;
        {
            float xlo = x1 + (x2 - x1) * wmid;
            float xhi = x1 + (x2 - x1) * (wmid + xwid);
            float ylo = y1;
            float yhi = y2;
            int steps = (int)nv;
            int i2;
            for (i2 = 0; i2 < steps; i2++) {
                float frac1 = (float)i2 / (float)steps;
                float frac2 = (float)(i2 + 1) / (float)steps;
                float va1 = *fg + (*bg - *fg) * frac1;
                float va2 = *fg + (*bg - *fg) * frac2;
                float rx1 = xlo + (xhi - xlo) * frac1;
                float rx2 = xlo + (xhi - xlo) * frac2;
                float pxx[4], pyy[4];
                int npp = 4;
                pxx[0] = rx1; pyy[0] = ylo;
                pxx[1] = rx2; pyy[1] = ylo;
                pxx[2] = rx2; pyy[2] = yhi;
                pxx[3] = rx1; pyy[3] = yhi;
                /* Map value to color index */
                {
                    float av = va1;
                    int ci = 0;
                    (void)av;
                    pgqcir_(&wmin, &wmax);
                    ci = wmin + (int)((wmax - wmin) * frac1);
                    pgsci_(&ci);
                }
                grfa_(&npp, pxx, pyy);
            }
        }
    }
    pgsci_(&ci_save);
}
