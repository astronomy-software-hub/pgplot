/* registry.c -- driver dispatch table.
 * Replaces the build-time generated grexec.f jump table of the
 * original. Drivers are appended here in original BUILT_DRIVERS order
 * as they are ported; until then the table is empty and no device is
 * available. */
#include "pgplot/driver.h"

const pg_driver *const pg_driver_table[] = {
    /* populated as drivers are ported */
};

const int pg_driver_count =
    (int)(sizeof(pg_driver_table) / sizeof(pg_driver_table[0]));
