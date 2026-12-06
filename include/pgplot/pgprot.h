/*
 * pgprot.h -- internal prototypes for translated PGPLOT routines.
 *
 * Naming: every translated Fortran routine keeps its original exported
 * symbol (lowercase + trailing underscore, gfortran convention), so
 * these are simultaneously the internal prototypes and the Fortran
 * ABI surface.
 *
 * ABI rules (gfortran, verified empirically -- see DESIGN.md 4.1b):
 *   - ALL scalar arguments (INTEGER, REAL, LOGICAL) are passed by
 *     REFERENCE (pointers), exactly as Fortran does;
 *   - CHARACTER arguments carry their hidden length as a trailing
 *     int parameter (by value);
 *   - INTEGER functions return int.
 * Internal callers must pass addresses, mirroring the original
 * Fortran CALL sites 1:1.
 */
#ifndef PGPLOT_PGPROT_H
#define PGPLOT_PGPROT_H

#include "pgstate.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---- util (pgstr.c/pgsys.c) ---- */
int   grtrim_(const char *s, int s_len);
void  grtoup_(char *dst, const char *src, int dst_len, int src_len);
int   gritoc_(const int *ival, char *str, int str_len);
int   grctoi_(const char *s, int *ipos, int s_len);
void  grgenv_(const char *name, char *value, int *l,
              int name_len, int value_len);
void  grwarn_(const char *text, int text_len);
void  grgmsg_(const int *status);
void  grgfil_(const char *type, char *name, int type_len, int name_len);

/* ---- GRPCKG layer ---- */
void  grinit_(void);
int   gropen_(const int *type, const int *dummy, const char *file,
              int *ident, int file_len);
int   grpars_(const char *spec, char *dev, int *type, int *append,
              int spec_len, int dev_len);
int   grdtyp_(const char *text, int text_len);
void  grslct_(const int *ident);
void  grclos_(void);
void  grterm_(void);
void  grbpic_(void);
void  grepic_(void);
void  grpage_(void);
void  gretxt_(void);
void  grprom_(void);
void  grqcap_(char *string, int string_len);
void  grarea_(const int *ident, const float *x0, const float *y0,
              const float *xsize, const float *ysize);
void  grsetc_(const int *ident, const float *xsize);
void  grchsz_(const int *ident, float *xsize, float *ysize,
              float *xspace, float *yspace);
void  grsize_(const int *ident, float *xszdef, float *yszdef,
              float *xszmax, float *yszmax, float *xperin, float *yperin);
void  grtrn0_(const float *xorg, const float *yorg,
              const float *xscale, const float *yscale);
void  grtran_(const int *ident, const float *xorg, const float *yorg,
              const float *xscale, const float *yscale);
void  grqtyp_(char *type, int *inter, int type_len);
void  grqcol_(int *ci1, int *ci2);
void  grsci_(const int *ic);
void  grqci_(int *c);
void  grslw_(const int *iw);
void  grqlw_(int *iwidth);
void  grsls_(const int *is);
void  grqls_(int *istyle);
void  grsfnt_(const int *if_);
void  grqfnt_(int *if_);
void  grscr_(const int *ci, const float *cr, const float *cg,
             const float *cb);
void  grsets_(const int *ident, const float *xsize, const float *ysize);
void  grfao_(const char *format, int *l, char *str,
             const int *v1, const int *v2, const int *v3, const int *v4,
             int format_len, int str_len);
void  grexec_(const int *idev, const int *ifunc, float *rbuf, int *nbuf,
              char *chr, int *lchr, int chr_cap);
void  grskpb_(const char *s, int *i, int s_len);
void  grqdev_(char *device, int *l, int device_len);
void  grqdt_(char *device, int device_len);

/* ---- sys layer ---- */
void  gruser_(char *string, int *length, int maxlen);
void  grdate_(char *string, int *slen, int maxlen);
int   grgcom_(char *string, const char *prompt, int *l,
              int string_len, int prompt_len);
void  grtter_(const char *string, int *same, int string_len);

/* ---- device drivers ---- */
void  nuldriv_(const int *ifunc, float *rbuf, int *nbuf, char *chr,
               int *lchr, int chr_cap, const int *mode);

/* ---- PGPLOT layer ---- */
void  pginit_(void);
int   pgnoto_(const char *rtn, int rtn_len);
int   pgopen_(const char *device, int device_len);
int   pgbeg_(const int *unit, const char *file, const int *nxsub,
             const int *nysub, int file_len);
int   pgbegin_(const int *unit, const char *file, const int *nxsub,
               const int *nysub, int file_len);
void  pgend_(void);
void  pgclos_(void);
void  pgslct_(const int *id);
void  pgask_(const int *flag);
void  pgbbuf_(void);
void  pgebuf_(void);
void  pgupdt_(void);
void  pgpage_(void);
void  pgpanl_(const int *ix, const int *iy);
void  pgpap_(const float *width, const float *aspect);
void  pgsubp_(const int *nxsub, const int *nysub);
void  pgsvp_(const float *xleft, const float *xright,
             const float *ybot, const float *ytop);
void  pgvsiz_(const float *xleft, const float *xright,
              const float *ybot, const float *ytop);
void  pgvstd_(void);
void  pgswin_(const float *x1, const float *x2,
              const float *y1, const float *y2);
void  pgvw_(void);
void  pgsch_(const float *size);
void  pgsci_(const int *ci);
void  pgslw_(const int *lw);
void  pgsls_(const int *ls);
void  pgscf_(const int *font);
void  pgsfs_(const int *fs);
void  pgsah_(const int *fs, const float *angle, const float *barb);
void  pgshs_(const float *angle, const float *sepn, const float *phase);
void  pgstbg_(const int *tbci);
void  pgsclp_(const int *state);
void  pgscir_(const int *icilo, const int *icihi);
void  pgsitf_(const int *itf);
void  pgscr_(const int *ci, const float *cr, const float *cg,
             const float *cb);
void  pgscrn_(const int *ci, const char *name, int *ier, int name_len);
void  pgqci_(int *ci);
void  pgqlw_(int *lw);
void  pgqls_(int *ls);
void  pgqch_(float *size);
void  pgqcf_(int *font);
void  pgqfs_(int *fs);
void  pgqah_(int *fs, float *angle, float *barb);
void  pgqhs_(float *angle, float *sepn, float *phase);
void  pgqtbg_(int *tbci);
void  pgqclp_(int *state);
void  pgqcir_(int *icilo, int *icihi);
void  pgqitf_(int *itf);
void  pgqvp_(const int *units, float *x1, float *x2, float *y1, float *y2);
void  pgqwin_(float *x1, float *x2, float *y1, float *y2);
void  pgqvsz_(const int *units, float *x1, float *x2, float *y1, float *y2);
void  pgqpos_(float *x, float *y);
void  pgqid_(int *id);
void  pgqinf_(const char *item, char *value, int *length,
              int item_len, int value_len);
void  pgqdt_(const int *n, char *type, int *tlen, char *descr, int *dlen,
             int *inter, int type_len, int descr_len);
void  pgqndt_(int *ndev);

#ifdef __cplusplus
}
#endif

#endif /* PGPLOT_PGPROT_H */
