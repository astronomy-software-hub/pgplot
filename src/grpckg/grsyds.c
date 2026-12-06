/* grsyds.c -- decode text into symbol numbers (port of src/grsyds.f).
 * Escape sequences: \\ \\u \\d \\b \\A \\x \\. \\(nnn) \\mn \\fn \\gn */
#include "pgprot.h"
#include "pgstr.h"

#include <string.h>

void grsyds_(int symbol[], int *nsymbs, const char *text, const int *font,
             int text_len)
{
    static const char fonts[] = "nrisNRIS";
    static const char greek[] =
        "ABGDEZYHIKLMNCOPRSTUFXQWabgdezyhiklmncoprstufxqw";
    int ch, ig, j, lentxt, ifont, mark;
    const char *t = text;

    ifont = *font;
    lentxt = text_len;
    *nsymbs = 0;
    j = 0;
    for (;;) {
        j++;
        if (j > lentxt)
            return;
        ch = (unsigned char)t[j - 1];
        if (ch < 0)
            ch = 32;
        if (ch > 303)
            ch = 32;
        if (ch == 92) { /* backslash */
            if (lentxt - j >= 1) {
                char nxt = t[j];
                if (nxt == '\\') {
                    j++;
                } else if (nxt == 'u' || nxt == 'U') {
                    symbol[(*nsymbs)++] = -1;
                    j++;
                    continue;
                } else if (nxt == 'd' || nxt == 'D') {
                    symbol[(*nsymbs)++] = -2;
                    j++;
                    continue;
                } else if (nxt == 'b' || nxt == 'B') {
                    symbol[(*nsymbs)++] = -3;
                    j++;
                    continue;
                } else if (nxt == 'A') {
                    symbol[(*nsymbs)++] = 2078;
                    j++;
                    continue;
                } else if (nxt == 'x') {
                    symbol[(*nsymbs)++] = 2235;
                    if (ifont == 1)
                        symbol[*nsymbs - 1] = 727;
                    j++;
                    continue;
                } else if (nxt == '.') {
                    symbol[(*nsymbs)++] = 2236;
                    if (ifont == 1)
                        symbol[*nsymbs - 1] = 729;
                    j++;
                    continue;
                } else if (nxt == '(') {
                    symbol[(*nsymbs)++] = 0;
                    j += 2;
                    while (j <= lentxt && t[j - 1] >= '0' && t[j - 1] <= '9') {
                        symbol[*nsymbs - 1] = symbol[*nsymbs - 1] * 10 +
                                              (t[j - 1] - '0');
                        j++;
                    }
                    if (j > lentxt || t[j - 1] != ')')
                        j--;
                    continue;
                } else if (nxt == 'm' || nxt == 'M') {
                    mark = 0;
                    j += 2;
                    if (j <= lentxt && t[j - 1] >= '0' && t[j - 1] <= '9') {
                        mark = mark * 10 + (t[j - 1] - '0');
                        j++;
                    }
                    if (j <= lentxt && t[j - 1] >= '0' && t[j - 1] <= '9') {
                        mark = mark * 10 + (t[j - 1] - '0');
                        j++;
                    }
                    j--;
                    (*nsymbs)++;
                    grsymk_(&mark, &ifont, &symbol[*nsymbs - 1]);
                    continue;
                } else if (nxt == 'f' || nxt == 'F') {
                    const char *f = strchr(fonts, t[j + 1]);
                    ifont = f ? (int)(f - fonts) + 1 : 0;
                    if (ifont > 4)
                        ifont -= 4;
                    if (ifont == 0)
                        ifont = 1;
                    j += 2;
                    continue;
                } else if (nxt == 'g' || nxt == 'G') {
                    const char *g = strchr(greek, t[j + 1]);
                    ig = g ? (int)(g - greek) + 1 : 0;
                    (*nsymbs)++;
                    {
                        int code = 255 + ig;
                        grsymk_(&code, &ifont, &symbol[*nsymbs - 1]);
                    }
                    j += 2;
                    continue;
                }
            }
        }
        (*nsymbs)++;
        grsymk_(&ch, &ifont, &symbol[*nsymbs - 1]);
    }
}
