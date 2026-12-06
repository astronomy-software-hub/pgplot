/* gruser.c -- get user name (port of sys/gruser.c, PG_PPU naming). */
#include "pgprot.h"

#include <string.h>
#include <unistd.h>

void gruser_(char *string, int *length, int maxlen)
{
    const char *user = getlogin();
    int i;

    if (!user)
        user = "";
    for (i = 0; i < maxlen && user[i]; i++)
        string[i] = user[i];
    /* Return the un-padded length. */
    *length = i;
    for (; i < maxlen; i++)
        string[i] = ' ';
}
