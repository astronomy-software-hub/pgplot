/* registry.c -- driver dispatch table.
 * Replaces the build-time generated grexec.f jump table of the
 * original. Drivers are appended in the original BUILT_DRIVERS order
 * as they are ported; device numbers therefore depend on the driver
 * set, exactly as in the original (where the order also followed the
 * configure-time BUILT_DRIVERS list).
 *
 * Original default order (gfortran/Linux configure output):
 *   1 EXDRIV  2 EXDRIV  3 PGDRIV  4 CADRIV  5 HGDRIV  6 LXDRIV
 *   7 HIDRIV  8 PSDRIV  ...      (NULL is slot 12 in the full build)
 * Until each driver is ported, only the NULL driver is registered. */
#include "pgprot.h"
#include "pgplot/driver.h"

#include <stddef.h>

static const pg_driver nudriv_driver = {
    { "NULL", NULL, NULL, NULL },
    nuldriv_
};

/* PSDRIV occupies four consecutive slots (MODE 1..4 selects
 * landscape/portrait x mono/color), as in the generated grexec.f. */
static const pg_driver psdriv_driver = {
    { "PS", "VPS", "CPS", "VCPS" },
    psdriv_
};

const pg_driver *const pg_driver_table[] = {
    &nudriv_driver,
    &psdriv_driver,
    &psdriv_driver,
    &psdriv_driver,
    &psdriv_driver,
};

const int pg_driver_count =
    (int)(sizeof(pg_driver_table) / sizeof(pg_driver_table[0]));
