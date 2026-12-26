// See fig_lang.h. A language is a table of pairs in flash, in the order of its keys: a word is found by halves, about
// nine comparisons, so it may be asked for in every frame.
#include "fig_lang.h"

#include <stddef.h>
#include <string.h>

#include "lang.h"
#include "settings.h"

static const char *const CODE[FIG_LANGS] = { "en", "es" }, *const NAME[FIG_LANGS] = { "English", "Español" };
static int lang;                             // English until fig__lang_init (safe mode without settings stays in it)
static uint32_t ver;

int fig_lang(void) { return lang; }
uint32_t fig_lang_version(void) { return ver; }
const char *fig_lang_name(int l) { return l >= 0 && l < FIG_LANGS ? NAME[l] : ""; }

static const char *find(const char *key)
{
    int lo = 0, hi = FIG_ES_N - 1;
    while (lo <= hi) {
        const int m = (lo + hi) / 2, d = strcmp(key, FIG_ES[m].en);
        if (!d) return FIG_ES[m].es;
        if (d < 0) hi = m - 1; else lo = m + 1;
    }
    return NULL;
}
const char *fig_tr_to(int l, const char *en)
{
    const char *w = l == FIG_LANG_ES && en ? find(en) : NULL;
    return w ? w : en;
}
const char *fig_tr(const char *en) { return fig_tr_to(lang, en); }
const char *fig_tr_in(const char *key, const char *en)
{
    const char *w = lang == FIG_LANG_ES ? find(key) : NULL;
    return w ? w : en;
}

void fig__lang_init(void)
{
    char b[4] = "";
    settings_get("lang", b, sizeof b);
    for (int i = 0; i < FIG_LANGS; i++) if (!strcmp(b, CODE[i])) lang = i;
}
void fig_lang_set(int l)
{
    if (l < 0 || l >= FIG_LANGS || l == lang) return;
    lang = l; ver++;
    settings_set("lang", CODE[l]);
    fig__things_lang();
}
int fig__lang_of(const char *code)
{
    for (int i = 0; code && i < FIG_LANGS; i++) if (!strcmp(code, CODE[i])) return i;
    return -1;
}
