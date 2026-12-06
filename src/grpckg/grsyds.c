/* grsyds.c -- decode text into symbol numbers (port of src/grsyds.f).
 * Escape sequences: \\ \\u \\d \\b \\A \\x \\. \\(nnn) \\mn \\fn \\gn
 *
 * GRSYDC is the same decoder but also reports, for every list entry,
 * the source character code and the font in effect.  GRTEXT uses it
 * for the optional native-text path; the symbol list is unchanged. */
#include "pgprot.h"
#include "pgstr.h"

#include <string.h>

/* Append one entry, recording the source character and font (if the
 * caller wants them).  A character code of -1 means "no native glyph;
 * fall back to the Hershey strokes". */
static void put_sym(int symbol[], int *n, int codes[], int fonts[],
                    int ifont, int sym, int code)
{
    symbol[*n] = sym;
    if (codes != NULL) {
        codes[*n] = code;
        fonts[*n] = ifont;
    }
    (*n)++;
}

static void grsyds_core(int symbol[], int *nsymbs, const char *text,
                        const int *font, int codes[], int fonts[],
                        int text_len)
{
    static const char fonts_tab[] = "nrisNRIS";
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
                    put_sym(symbol, nsymbs, codes, fonts, ifont, -1, -1);
                    j++;
                    continue;
                } else if (nxt == 'd' || nxt == 'D') {
                    put_sym(symbol, nsymbs, codes, fonts, ifont, -2, -1);
                    j++;
                    continue;
                } else if (nxt == 'b' || nxt == 'B') {
                    put_sym(symbol, nsymbs, codes, fonts, ifont, -3, -1);
                    j++;
                    continue;
                } else if (nxt == 'A') {
                    put_sym(symbol, nsymbs, codes, fonts, ifont, 2078, -1);
                    j++;
                    continue;
                } else if (nxt == 'x') {
                    put_sym(symbol, nsymbs, codes, fonts, ifont,
                            ifont == 1 ? 727 : 2235, -1);
                    j++;
                    continue;
                } else if (nxt == '.') {
                    put_sym(symbol, nsymbs, codes, fonts, ifont,
                            ifont == 1 ? 729 : 2236, -1);
                    j++;
                    continue;
                } else if (nxt == '(') {
                    put_sym(symbol, nsymbs, codes, fonts, ifont, 0, -1);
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
                    if (codes != NULL) {
                        codes[*nsymbs - 1] = -1;
                        fonts[*nsymbs - 1] = ifont;
                    }
                    continue;
                } else if (nxt == 'f' || nxt == 'F') {
                    const char *f = strchr(fonts_tab, t[j + 1]);
                    ifont = f ? (int)(f - fonts_tab) + 1 : 0;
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
                    if (codes != NULL) {
                        codes[*nsymbs - 1] = -1;
                        fonts[*nsymbs - 1] = ifont;
                    }
                    j += 2;
                    continue;
                }
            }
        }
        {
            int sym;
            grsymk_(&ch, &ifont, &sym);
            put_sym(symbol, nsymbs, codes, fonts, ifont, sym, ch);
        }
    }
}

void grsyds_(int symbol[], int *nsymbs, const char *text, const int *font,
             int text_len)
{
    grsyds_core(symbol, nsymbs, text, font, NULL, NULL, text_len);
}

void grsydc_(int symbol[], int *nsymbs, const char *text, const int *font,
             int codes[], int fonts[], int text_len)
{
    grsyds_core(symbol, nsymbs, text, font, codes, fonts, text_len);
}
