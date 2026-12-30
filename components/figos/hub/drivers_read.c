// The drivers' language (drivers.h, docs/drivers.md), read and checked. A file comes from anybody: a line that isn't understood
// refuses all of it, every number has its limits, and what's read says which line was wrong and why. tools/host/src/fuzz.c
// gives it files made of chance.
#include "drivers.h"

#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "esp_heap_caps.h"
#include "fig_lang.h"
#include "fig_things.h"

// ----- the words -----

enum { CAN_WRITE = 1, CAN_SCALE = 2, CAN_INVERT = 4 };
static const struct { const char *word; uint16_t what; uint8_t may; } VALUE[] = {
    { "on", FIG_THING_ON, CAN_WRITE | CAN_INVERT },
    { "level", FIG_THING_LEVEL, CAN_WRITE | CAN_SCALE | CAN_INVERT },
    { "warmth", FIG_THING_WARMTH, CAN_WRITE | CAN_SCALE | CAN_INVERT },
    { "position", FIG_THING_POSITION, CAN_WRITE | CAN_SCALE | CAN_INVERT },
    { "target", FIG_THING_TARGET, CAN_WRITE | CAN_SCALE },
    { "temperature", FIG_THING_TEMPERATURE, CAN_SCALE },
    { "humidity", FIG_THING_HUMIDITY, CAN_SCALE | CAN_INVERT },
    { "power", FIG_THING_POWER, CAN_SCALE },
    { "energy", FIG_THING_ENERGY, CAN_SCALE },
    { "battery", FIG_THING_BATTERY, CAN_SCALE | CAN_INVERT },
    { "active", FIG_THING_ACTIVE, CAN_INVERT },
};
static const struct { const char *word; int8_t kind; } KIND[] = {
    { "plug", FIG_THING_PLUG }, { "light", FIG_THING_LIGHT }, { "blinds", FIG_THING_BLINDS }, { "thermostat", FIG_THING_THERMOSTAT }, { "climate", FIG_THING_CLIMATE },
    { "door", FIG_THING_DOOR }, { "motion", FIG_THING_MOTION }, { "leak", FIG_THING_LEAK }, { "smoke", FIG_THING_SMOKE },
};
static const struct { const char *word; uint8_t type; int64_t least, most; } TYPE[] = {      // (the ZCL's)
    { "bool", 0x10, 0, 1 }, { "map8", 0x18, 0, 0xFF }, { "map16", 0x19, 0, 0xFFFF }, { "u8", 0x20, 0, 0xFF }, { "u16", 0x21, 0, 0xFFFF }, { "u32", 0x23, 0, INT32_MAX },
    { "s8", 0x28, -128, 127 }, { "s16", 0x29, -32768, 32767 }, { "s32", 0x2B, INT32_MIN, INT32_MAX }, { "enum8", 0x30, 0, 0xFF }, { "enum16", 0x31, 0, 0xFFFF },
};
#define N(a) (int)(sizeof a / sizeof a[0])

static const char W_TEXT[] = TRN("It isn\xE2\x80\x99t plain text"), W_LONG[] = TRN("Longer than 3 KB"), W_WORD[] = TRN("A word it doesn\xE2\x80\x99t know"),
                  W_NUMBER[] = TRN("A number out of range"), W_SHORT[] = TRN("Something is missing"), W_CANT[] = TRN("That value can\xE2\x80\x99t do that"),
                  W_TWICE[] = TRN("Said twice"), W_MANY[] = TRN("Too many lines like it"), W_MODEL[] = TRN("No model: whom is it for?"), W_NOTHING[] = TRN("It changes nothing"),
                  W_MEMORY[] = TRN("Not enough memory");

// ----- a file read -----

/// The next word of a line, made 0-terminated in place; NULL at its end.
static char *word(char **p)
{
    char *s = *p;
    while (*s == ' ' || *s == '\t') s++;
    if (!*s) { *p = s; return NULL; }
    char *e = s;
    while (*e && *e != ' ' && *e != '\t') e++;
    *p = *e ? e + 1 : e;
    *e = 0;
    return s;
}
/// A whole number, 0x… too, from least to most.
static bool whole(const char *s, int64_t least, int64_t most, int64_t *v)
{
    char *end;
    if (!s || !*s || strlen(s) > 12) return false;
    const bool hex = !strncasecmp(s, "0x", 2);
    if (!strchr(hex ? "0123456789abcdefABCDEF" : "-0123456789", hex ? s[2] : s[0]) || (hex && !s[2])) return false;
    *v = strtoll(hex ? s + 2 : s, &end, hex ? 16 : 10);
    return !*end && *v >= least && *v <= most;
}
static bool decimal(const char *s, float *v)
{
    if (!s || !*s || strlen(s) > 12 || strspn(s, "0123456789.") != strlen(s)) return false;
    char *end;
    *v = strtof(s, &end);
    return !*end && *v >= 0.0001f && *v <= 10000;
}
static int value_word(const char *w) { for (int i = 0; w && i < N(VALUE); i++) if (!strcasecmp(w, VALUE[i].word)) return i; return -1; }
static int type_word(const char *w) { for (int i = 0; w && i < N(TYPE); i++) if (!strcasecmp(w, TYPE[i].word)) return i; return -1; }

/// What follows a value: scale N, invert, ignore (a standard one), enum (a data point), write (with its type for an attribute).
static const char *how(char *p, int v, drv_rule_t *r)
{
    char *w;
    bool any = false;
    r->what = VALUE[v].what;
    while ((w = word(&p))) {
        any = true;
        if (!strcasecmp(w, "scale")) {
            if (!(VALUE[v].may & CAN_SCALE)) return W_CANT;
            if (!(w = word(&p))) return W_SHORT;
            if (!decimal(w, &r->scale)) return W_NUMBER;
        } else if (!strcasecmp(w, "invert")) {
            if (!(VALUE[v].may & CAN_INVERT)) return W_CANT;
            r->invert = true;
        } else if (!strcasecmp(w, "ignore") && r->from == DRV_STD) r->off = true;
        else if (!strcasecmp(w, "enum") && r->from == DRV_DP) r->type = 4;
        else if (!strcasecmp(w, "write") && r->from != DRV_STD) {
            if (!(VALUE[v].may & CAN_WRITE)) return W_CANT;
            r->write = true;
            if (r->from == DRV_ATTR) {
                const int t = type_word(w = word(&p));
                if (t < 0) return w ? W_WORD : W_SHORT;
                r->type = TYPE[t].type;
            }
        } else return W_WORD;
    }
    return any || r->from != DRV_STD ? NULL : W_SHORT;
}
/// CLUSTER ATTRIBUTE, two numbers of 16 bits.
static const char *place(char **p, drv_rule_t *r)
{
    int64_t c, a;
    const char *w = word(p), *x = word(p);
    if (!w || !x) return W_SHORT;
    if (!whole(w, 0, 0xFFFF, &c) || !whole(x, 0, 0xFFFF, &a)) return W_NUMBER;
    r->cluster = (uint16_t)c; r->attr = (uint16_t)a;
    return NULL;
}
static const char *maker_code(char **p, drv_rule_t *r)       // [maker CODE], when it's next
{
    char *at = *p;
    while (*at == ' ' || *at == '\t') at++;
    int64_t v;
    if (strncasecmp(at, "maker", 5) || (at[5] != ' ' && at[5] != '\t')) return NULL;
    word(p);
    if (!whole(word(p), 1, 0xFFFF, &v)) return W_NUMBER;
    r->maker = (uint16_t)v;
    return NULL;
}
/// As the hub keeps what a device calls itself: plain letters, cut to fit (zigbee.c words_of).
static bool name_words(const char *s, char *out, int cap)
{
    int k = 0;
    while (*s == ' ' || *s == '\t') s++;
    for (; *s && k < cap - 1; s++) if (*s >= ' ' && *s < 127) out[k++] = *s;
    while (k && out[k - 1] == ' ') k--;
    out[k] = 0;
    return k > 0;
}
static const char *line_read(char *p, drv_t *d, int joins, int attrs)
{
    char *w = word(&p);
    const char *why;
    int64_t n;
    if (!strcasecmp(w, "model")) {
        if (d->model[0]) return W_TWICE;
        return name_words(p, d->model, sizeof d->model) ? NULL : W_SHORT;
    }
    if (!strcasecmp(w, "maker")) {
        if (d->makers == DRV_MAKERS) return W_MANY;
        if (!name_words(p, d->maker[d->makers], sizeof d->maker[0])) return W_SHORT;
        d->makers++;
        return NULL;
    }
    if (!strcasecmp(w, "kind")) {
        if (d->kind >= 0) return W_TWICE;
        if (!(w = word(&p))) return W_SHORT;
        for (int i = 0; i < N(KIND); i++) if (!strcasecmp(w, KIND[i].word)) d->kind = KIND[i].kind;
        return d->kind < 0 || word(&p) ? W_WORD : NULL;
    }
    if (!strcasecmp(w, "clock")) {
        if (!whole(word(&p), 1970, 2000, &n) || (n != 1970 && n != 2000)) return W_NUMBER;
        d->since2000 = n == 2000;
        return word(&p) ? W_WORD : NULL;
    }
    if (d->n == DRV_RULES) return W_MANY;
    drv_rule_t *r = &d->r[d->n];
    *r = (drv_rule_t){ .scale = 1 };
    if (!strcasecmp(w, "dp")) {
        r->from = DRV_DP;
        if (!(w = word(&p))) return W_SHORT;
        if (!whole(w, 1, 255, &n)) return W_NUMBER;
        r->dp = (uint8_t)n;
        for (int i = 0; i < d->n; i++) if (d->r[i].from == DRV_DP && d->r[i].dp == r->dp) return W_TWICE;
        const int v = value_word(w = word(&p));
        if (v < 0) return w ? W_WORD : W_SHORT;
        r->type = VALUE[v].what == FIG_THING_ON ? 1 : 2;
        if ((why = how(p, v, r))) return why;
    } else if (!strcasecmp(w, "attr")) {
        if (attrs == DRV_ATTRS) return W_MANY;
        r->from = DRV_ATTR;
        if ((why = place(&p, r)) || (why = maker_code(&p, r))) return why;
        for (int i = 0; i < d->n; i++) if (d->r[i].from == DRV_ATTR && d->r[i].cluster == r->cluster && d->r[i].attr == r->attr) return W_TWICE;
        const int v = value_word(w = word(&p));
        if (v < 0) return w ? W_WORD : W_SHORT;
        if ((why = how(p, v, r))) return why;
    } else if (!strcasecmp(w, "on-join")) {
        if (joins == DRV_JOINS) return W_MANY;
        r->from = DRV_JOIN;
        if (!(w = word(&p))) return W_SHORT;
        if (strcasecmp(w, "write")) return W_WORD;
        if ((why = place(&p, r))) return why;
        const int t = type_word(w = word(&p));
        if (t < 0) return w ? W_WORD : W_SHORT;
        if (!(w = word(&p))) return W_SHORT;
        if (!whole(w, TYPE[t].least, TYPE[t].most, &n)) return W_NUMBER;
        r->type = TYPE[t].type; r->n = (int32_t)n;
        if ((why = maker_code(&p, r))) return why;
        if (word(&p)) return W_WORD;
    } else {
        const int v = value_word(w);
        if (v < 0) return W_WORD;
        for (int i = 0; i < d->n; i++) if (d->r[i].from == DRV_STD && d->r[i].what == VALUE[v].what) return W_TWICE;
        if ((why = how(p, v, r))) return why;
    }
    if (r->write) for (int i = 0; i < d->n; i++) if (d->r[i].write && d->r[i].what == r->what) return W_TWICE;
    if (r->from == DRV_DP || r->from == DRV_ATTR) d->given |= r->what;
    if (r->off) d->off |= r->what;
    if (r->write) d->write |= r->what;
    d->n++;
    return NULL;
}
static int8_t guess(const drv_t *d)      // what a device with those values must be
{
    const uint16_t g = d->given;
    return g & FIG_THING_POSITION ? FIG_THING_BLINDS : g & FIG_THING_TARGET ? FIG_THING_THERMOSTAT : g & (FIG_THING_LEVEL | FIG_THING_WARMTH) ? FIG_THING_LIGHT
         : g & FIG_THING_ON ? FIG_THING_PLUG : g & FIG_THING_ACTIVE ? FIG_THING_MOTION : g & (FIG_THING_TEMPERATURE | FIG_THING_HUMIDITY) ? FIG_THING_CLIMATE : FIG_THING_OTHER;
}
drv_t *drv_read(const char *text, int len, drv_error_t *e)
{
    *e = (drv_error_t){ 0 };
    if (len > DRV_TEXT_MAX) { e->why = W_LONG; return NULL; }
    if (len >= 3 && !memcmp(text, "\xEF\xBB\xBF", 3)) { text += 3; len -= 3; }                // (Windows' Notepad puts it there)
    drv_t *d = heap_caps_calloc(1, sizeof *d + DRV_RULES * sizeof d->r[0], MALLOC_CAP_SPIRAM);
    if (!d) { e->why = W_MEMORY; return NULL; }
    d->kind = -1;
    int joins = 0, attrs = 0;
    for (int at = 0; at < len && !e->why;) {
        char b[112];
        int k = 0, over = 0;
        e->line++;
        for (; at < len && text[at] != '\n'; at++) {
            const uint8_t c = (uint8_t)text[at];
            if ((c < ' ' && c != '\t' && c != '\r') || c == 127) { e->why = W_TEXT; break; }
            if (c == '\r') continue;
            if (k < (int)sizeof b - 1) b[k++] = (char)c; else over = 1;
        }
        at++;
        b[k] = 0;
        for (int i = 0; i < k; i++) if (b[i] == '#' && (!i || b[i - 1] == ' ' || b[i - 1] == '\t')) { b[i] = 0; over = 0; break; }
        if (e->why || b[strspn(b, " \t")] == 0) continue;
        if (over) { e->why = W_WORD; continue; }
        const int n = d->n;
        e->why = line_read(b, d, joins, attrs);
        if (!e->why && d->n > n) { joins += d->r[n].from == DRV_JOIN; attrs += d->r[n].from == DRV_ATTR; }
    }
    if (!e->why) {
        e->line = 0;
        if (!d->model[0]) e->why = W_MODEL;
        else if (!d->n && d->kind < 0) e->why = W_NOTHING;
    }
    if (e->why) { heap_caps_free(d); return NULL; }
    d->guess = guess(d);
    drv_t *s = heap_caps_realloc(d, sizeof *d + d->n * sizeof d->r[0], MALLOC_CAP_SPIRAM);     // (as long as it needs)
    return s ? s : d;
}
bool drv_name(const char *file, char out[DRV_NAME])
{
    const char *dot = strrchr(file, '.'), *end = dot ? dot : file + strlen(file);
    int k = 0;
    for (; file < end && k < DRV_NAME - 1; file++) {
        char c = *file;
        if (c >= 'A' && c <= 'Z') c += 32;
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) c = '-';
        if (c == '-' && (!k || out[k - 1] == '-')) continue;
        out[k++] = c;
    }
    while (k && out[k - 1] == '-') k--;
    out[k] = 0;
    return k > 0;
}
