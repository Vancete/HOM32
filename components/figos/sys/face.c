// The watch faces (design/os/face-model.md): Tall (sys/tall.c: the time as large as the glass, the one a square glass
// shows) and four after the Pixel Device 4 defaults (Modular, the one a round glass shows; Bold; Companion, the face with
// an app's hero; Card, after "Reveal"), typed complication data from registered providers, the renderers that fit any data
// into its slot, the digit roll on the minute, the wake motion and the ongoing-activity chip at 6 o'clock. The glass
// decides the face: nothing on screen changes it (the console's "face CODE" does, until the next start).
//
// Cost (design/os/performance.md): a face is drawn from state only, so the frame loop's probe skips every frame
// between minutes. What changes the frame: the minute (the digit roll: the time's box), a value (its slot), a running
// countdown's slot (once a second), the ongoing chip's turning ring (64 × 64 px a frame) and the hero while it animates
// (its box).
#include "sem.h"
#include "fig_os.h"
#include "face.h"

#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "fig_home.h"
#include "fig_notify.h"
#include "figos.h"
#include "fig_list.h"
#include "shapes.h"
#include "widgets.h"
#include "fig_dialog.h"
#include "fig_clock.h"
#include "tall.h"

extern const fig_screen_t FIG_SCREEN_FACE;

#define C 233.0f
#define PI_F FIG_PI
static inline float clamp01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
static inline float lerpf(float a, float b, float t) { return a + (b - a) * t; }

// ===== the face's colour: the one of every screen (colour_ui.c) in the face's own tones, for the date chip, arcs, icons and
// Bold's numerals; the rest near-white on black =====
// Tones of the seed (material-color-utilities HCT, as faces.js applyColour): accent 80/40, bold 90/34, chip 24/14,
// onChip 92/14, track 24/8, disk 12/6, disk2 17/8, ink 96/6, dim 70/8 (tone/chroma); generated with the
// prototype's MCU, the green and the rose by the same recipe. A seed that isn't here: the first.
enum { FC_ACCENT, FC_BOLD, FC_CHIP, FC_ONCHIP, FC_TRACK, FC_DISK, FC_DISK2, FC_INK, FC_DIM, FC_N };
static const struct { uint32_t seed, c[FC_N]; } PALS[] = {
    { 0x8858F8, { 0xd0bcff, 0xe9ddff, 0x3c3747, 0xeee4fb, 0x3b3840, 0x211f24, 0x2b2931, 0xf8f2fa, 0xafa9b4 } },
    { 0x9BC2E5, { 0x90cdff, 0xcce5ff, 0x2e3b46, 0xdceaf9, 0x343a40, 0x1c2024, 0x252b30, 0xf1f4f9, 0xa6acb3 } },
    { 0xF3AE07, { 0xf2be61, 0xffdea9, 0x443721, 0xfbe5c6, 0x40382c, 0x241f17, 0x30291e, 0xfdf2e5, 0xb6a999 } },
    { 0xD97757, { 0xffb4a6, 0xffdad4, 0x4c332f, 0xffe2dd, 0x443633, 0x271d1c, 0x342724, 0xfff0ee, 0xbca7a3 } },
    { 0x4CAF50, { 0x9bd595, 0xbfefb7, 0x303d2d, 0xddedd7, 0x353b32, 0x1d211b, 0x252c24, 0xf1f5ec, 0xa7ada2 } },
    { 0xF06292, { 0xffafd3, 0xffd8e7, 0x48333c, 0xffe0eb, 0x42363b, 0x251d20, 0x32272b, 0xfff0f4, 0xb8a7ac } },
};
static fig_color_t FC[FC_N], ERR, TER;

static void colours(void)
{
    static uint32_t of = UINT32_MAX;                       // the seed they were made for
    if (of != fig_system_seed()) {
        of = fig_system_seed();
        int p = 0;
        for (int i = 1; i < (int)(sizeof PALS / sizeof PALS[0]); i++) if (PALS[i].seed == of) p = i;
        for (int i = 0; i < FC_N; i++) FC[i] = fig_hex(PALS[p].c[i]);
        const fig_theme_t *th = fig_theme_for_seed(0x8858F8);
        ERR = th->error; TER = th->tertiary;
    }
}

// ===== providers: the apps' (fig_app_t.complications), the system's, and the old calls' (shims) =====

typedef struct { const fig_comp_provider_t *p; const fig_app_t *app; } reg_t;
#define MAXPROV 32
static reg_t *reg;                 // [MAXPROV], PSRAM
static int nreg = -1, regApps = -1;
static uint32_t regVer;                // bumps when the registry is rebuilt (assignments are resolved again)

// sys.battery: the battery as short text ("82%") or a ranged value; the bolt while charging; error at ≤ 15 %
extern const fig_screen_t FIG_SCREEN_BATTERY;
static bool battery_get(fig_comp_type_t type, fig_comp_data_t *d)
{
    bool usb = false, charging = false;
    int b = board_battery(&usb, &charging);
    if (b < 0 || !(board_caps() & BOARD_CAP_BATTERY)) { d->type = FIG_COMP_EMPTY; return true; }   // no battery: the slot goes
    if (b > 100) b = 100;
    snprintf(d->text, sizeof d->text, "%d%%", b);
    d->icon = charging ? FIG_ICON_BOLT : FIG_ICON_BATTERY;
    d->value = (float)b; d->min = 0; d->max = 100;
    d->tint = b <= 15 && !charging ? FIG_TINT_ERROR : FIG_TINT_NORMAL;
    snprintf(d->desc, sizeof d->desc, charging ? TR("Battery %d %%, charging") : TR("Battery %d %%"), b);
    (void)type;
    return true;
}
static void battery_tap(void) { fig_nav_push(&FIG_SCREEN_BATTERY, FIG_ENTER_PUSH); }
static const fig_comp_provider_t SYS_BATTERY = { .id = "sys.battery", .name = TRN("Battery"),
    .types = FIG_COMP_T(FIG_COMP_SHORT_TEXT) | FIG_COMP_T(FIG_COMP_RANGED_VALUE), .get = battery_get, .on_tap = battery_tap };

// app shortcuts (API 1.6, Wear's "App shortcut"): for each app with artwork (fig_app_t.icon_image), "<app>.app", a
// SMALL_IMAGE of its icon; a tap opens it (the provider has no on_tap: the app's on_open, grown out of the slot)
#define NSHORT 8
static struct short_s { const fig_app_t *app; char id[32]; fig_comp_provider_t p; } *shorts;   // [NSHORT], PSRAM
static int nshort;
static void short_draw(const fig_xf_t *f, float a, float cx, float cy, float d, const void *ctx)
{
    const fig_app_t *app; memcpy(&app, ctx, sizeof app);
    fig_app_icon(f, a, app, cx, cy, d);
}
static bool short_fill(int i, fig_comp_data_t *d)
{
    d->type = FIG_COMP_SMALL_IMAGE; d->draw_image = short_draw;
    memcpy(d->image_ctx, &shorts[i].app, sizeof shorts[i].app);
    snprintf(d->desc, sizeof d->desc, "%s", shorts[i].app->name);
    return true;
}
#define SHORT_GET(n) static bool short_get##n(fig_comp_type_t t, fig_comp_data_t *d) { (void)t; return short_fill(n, d); }
SHORT_GET(0) SHORT_GET(1) SHORT_GET(2) SHORT_GET(3) SHORT_GET(4) SHORT_GET(5) SHORT_GET(6) SHORT_GET(7)
static bool (*const SHORT_GETS[NSHORT])(fig_comp_type_t, fig_comp_data_t *) = { short_get0, short_get1, short_get2, short_get3,
                                                                                 short_get4, short_get5, short_get6, short_get7 };
static void shorts_build(void)
{
    if (!shorts) shorts = heap_caps_calloc(NSHORT, sizeof *shorts, MALLOC_CAP_SPIRAM);
    nshort = 0;
    for (int i = 0; shorts && i < fig_app_count() && nshort < NSHORT; i++) {
        const fig_app_t *a = fig_app_at(i);
        if (!a->icon_image) continue;
        struct short_s *e = &shorts[nshort];
        e->app = a;
        snprintf(e->id, sizeof e->id, "%s.app", a->id);
        e->p = (fig_comp_provider_t){ .id = e->id, .name = a->name,
                                      .types = FIG_COMP_T(FIG_COMP_SMALL_IMAGE), .get = SHORT_GETS[nshort] };
        nshort++;
    }
}

static void reg_build(void)
{
    if (!reg) reg = heap_caps_calloc(MAXPROV, sizeof *reg, MALLOC_CAP_SPIRAM);
    if (!reg) { nreg = 0; return; }
    if (nreg >= 0 && regApps == fig_app_count()) return;
    nreg = 0;
    reg[nreg++] = (reg_t){ &SYS_BATTERY, NULL };
    for (int i = 0; i < fig_app_count(); i++) {
        const fig_app_t *a = fig_app_at(i);
        for (int k = 0; a->complications && a->complications[k] && nreg < MAXPROV; k++) reg[nreg++] = (reg_t){ a->complications[k], a };
    }
    shorts_build();
    for (int i = 0; i < nshort && nreg < MAXPROV; i++) reg[nreg++] = (reg_t){ &shorts[i].p, shorts[i].app };
    {
        int want = 1 + nshort;
        for (int i = 0; i < fig_app_count(); i++) for (int k = 0; fig_app_at(i)->complications && fig_app_at(i)->complications[k]; k++) want++;
        static bool told;
        if (want > MAXPROV && !told) { told = true; ESP_LOGW("figos", "%d complication providers, %d kept (MAXPROV)", want, MAXPROV); }
    }
    regApps = fig_app_count();
    regVer++;
}
static int reg_find(const char *id)
{
    reg_build();
    for (int i = 0; id && i < nreg; i++) if (!strcmp(reg[i].p->id, id)) return i;
    return -1;
}

// heroes: apps with one (the old call's too)
static const fig_face_hero_t *hero_of(const fig_app_t *a) { return a ? a->hero : NULL; }
static const fig_app_t *hero_app(const char *id)
{
    for (int i = 0; i < fig_app_count(); i++) { const fig_app_t *a = fig_app_at(i); if (hero_of(a) && (!id || !strcmp(a->id, id))) return a; }
    return NULL;
}

// ===== the faces: their layout (face-model.md §2; faces.js FACES) =====

enum { SH_CIRCLE, SH_INLINE, SH_CHIP };
typedef struct {
    const char *id;
    uint8_t shape;
    float x, y, d;                 // centre; diameter (circle) or the widest it may be (inline, chip)
    uint8_t order[3];              // the types it shows, in order (the first the provider also gives wins)
    const char *def[3];            // default providers, the first one there wins (Wear's default policy)
} slot_t;
typedef struct {
    const char *code;
    int n;
    slot_t s[3];
    bool hero;                     // its hero box: (135, 214) 196 × 146, the caption under it at y 362
} face_t;
enum { F_TALL, F_MODULAR, F_BOLD, F_COMPANION, F_CARD, NFACES };
#define RV FIG_COMP_RANGED_VALUE
#define ST FIG_COMP_SHORT_TEXT
#define SI FIG_COMP_SMALL_IMAGE
static const face_t FACES[NFACES] = {
    [F_TALL] = { "tl", 0, { { 0 } } },                           // no slots: its values take turns with the time (sys/tall.c)
    [F_MODULAR] = { "md", 3, {
        { "l", SH_CIRCLE, 118, 306, 92, { RV, ST, SI }, { "sys.battery" } },
        { "b", SH_CIRCLE, 233, 306, 92, { ST, SI, RV }, { "home.on" } },
        { "r", SH_CIRCLE, 348, 306, 92, { RV, ST, SI }, { "home.warm" } } } },
    [F_BOLD] = { "bd", 1, { { "m", SH_INLINE, 0, 227, 150, { ST, RV, SI }, { "sys.battery" } } } },
    [F_COMPANION] = { "co", 2, {
        { "l", SH_CIRCLE, 76, 300, 88, { RV, ST, SI }, { "sys.battery" } },
        { "r", SH_CIRCLE, 390, 300, 88, { RV, ST, SI }, { "home.warm" } } }, true },
    [F_CARD] = { "cd", 3, {
        { "c", SH_CHIP, 233, 262, 200, { ST, RV, SI }, { "sys.battery" } },
        { "l", SH_CIRCLE, 140, 362, 84, { ST, SI, RV }, { "home.on" } },
        { "r", SH_CIRCLE, 326, 362, 84, { RV, ST, SI }, { "home.warm" } } } },
};
#define HERO_X 135.0f
#define HERO_Y 214.0f
#define HERO_W 196.0f
#define HERO_H 146.0f
#define HERO_CAP_Y 362.0f

static int curFace = FIG_GLASS_CORNER ? F_TALL : F_MODULAR;       // the face shown (a round glass cuts Tall's figures)
// ===== slots: who fills each (settings fc.<face>.<slot>; "none": Nothing), and their data =====

typedef struct {
    int prov;                      // reg index, −1: empty
    fig_comp_data_t d;             // the last data (as the provider gave it)
    bool have, expiredAsked;       // (asked again once at its expiry)
    fig_spring_t arc, pop;             // a ranged value springs from its old value; a count pops
} slotc_t;
static slotc_t *SC;                // [NFACES][3], PSRAM
static uint32_t asgVer = (uint32_t)-1;
static char heroId[NFACES][32];
static bool dirtyAll = true;
static char dirtyId[4][32];
static uint32_t heroVer;           // bumps on fig_comp_changed("<app>.hero"): a still hero is drawn again
static int ndirty;

// A product built with figOS may name its own default provider for a slot (the face's code, the slot's id), tried
// before the OS's defaults; this weak definition names none, and a product's own definition replaces it.
__attribute__((weak)) const char *fig__face_product_default(const char *face, const char *slot)
{
    (void)face; (void)slot;
    return NULL;
}

static void slot_key(char *k, size_t n, int fi, const char *slot) { snprintf(k, n, "fc.%s.%s", FACES[fi].code, slot); }

static void resolve(void)
{
    reg_build();
    if (asgVer == regVer) return;
    asgVer = regVer;
    for (int fi = 0; fi < NFACES; fi++) {
        for (int si = 0; si < FACES[fi].n; si++) {
            const slot_t *s = &FACES[fi].s[si];
            char k[16], v[32] = "";
            slot_key(k, sizeof k, fi, s->id);
            int p = -1;
            if (settings_get(k, v, sizeof v)) p = strcmp(v, "none") ? reg_find(v) : -1;   // an app that went: empty
            else {
                const char *pd = fig__face_product_default(FACES[fi].code, s->id);
                if (pd) p = reg_find(pd);
                for (int j = 0; j < 3 && s->def[j] && p < 0; j++) p = reg_find(s->def[j]);
            }
            SC[fi * 3 + si].prov = p;
        }
        if (FACES[fi].hero) {
            char k[16], v[32] = "";
            slot_key(k, sizeof k, fi, "hero");
            const fig_app_t *a = settings_get(k, v, sizeof v) ? (strcmp(v, "none") ? hero_app(v) : NULL) : hero_app(NULL);
            snprintf(heroId[fi], sizeof heroId[fi], "%s", a ? a->id : "");
        }
    }
    dirtyAll = true;
}

static bool provides(const fig_comp_provider_t *p, int t) { return p && (p->types & FIG_COMP_T(t)); }

/// What a slot shows now from its provider (Wear's rule: the slot's first type the provider also gives).
static void query(int fi, int si)
{
    slotc_t *c = &SC[fi * 3 + si];
    const slot_t *s = &FACES[fi].s[si];
    fig_comp_data_t d;
    memset(&d, 0, sizeof d);
    d.icon = -1;
    if (c->prov < 0) d.type = FIG_COMP_EMPTY;
    else {
        const fig_comp_provider_t *p = reg[c->prov].p;
        int type = -1;
        for (int j = 0; j < 3 && s->order[j]; j++) if (provides(p, s->order[j])) { type = s->order[j]; break; }
        if (type < 0) d.type = FIG_COMP_EMPTY;
        else {
            d.type = (fig_comp_type_t)type;
            bool ok = p->get && p->get((fig_comp_type_t)type, &d);
            if (!ok) d.type = FIG_COMP_NO_DATA;
            else if (d.type != type && d.type != FIG_COMP_EMPTY && d.type != FIG_COMP_NO_DATA) d.type = (fig_comp_type_t)type;
            d.text[sizeof d.text - 1] = d.title[sizeof d.title - 1] = d.long_text[sizeof d.long_text - 1] = d.desc[sizeof d.desc - 1] = 0;
        }
    }
    // motion on a change: a ranged value springs from where it was; a count with an image pops
    if (c->have && c->d.type == d.type && fi == curFace) {
        if (d.type == FIG_COMP_RANGED_VALUE && d.count_to == 0 && d.count_from == 0 && d.value != c->d.value) {
            float r0 = clamp01((c->d.value - c->d.min) / fmaxf(1e-6f, c->d.max - c->d.min));
            fig_spring_init(&c->arc, r0, FIG_SPRING_WEAR_EXPRESSIVE_DEFAULT_SPATIAL, 0.001f);
            fig_spring_to(&c->arc, clamp01((d.value - d.min) / fmaxf(1e-6f, d.max - d.min)));
        }
        if (d.type == FIG_COMP_SHORT_TEXT && d.draw_image && strcmp(d.text, c->d.text)) {
            fig_spring_init(&c->pop, 1.25f, FIG_SPRING_WEAR_EXPRESSIVE_FAST_SPATIAL, 0.001f);
            fig_spring_to(&c->pop, 1);
        }
    }
    if (d.valid_until != c->d.valid_until) c->expiredAsked = false;
    c->d = d; c->have = true;
}

void fig_comp_changed(const char *id)
{
    if (!id) { dirtyAll = true; heroVer++; return; }
    size_t l = strlen(id);
    if (l > 5 && !strcmp(id + l - 5, ".hero")) { heroVer++; return; }   // a hero's still look changed
    for (int i = 0; i < ndirty; i++) if (!strcmp(dirtyId[i], id)) return;
    if (ndirty < 4) snprintf(dirtyId[ndirty++], sizeof dirtyId[0], "%s", id);
    else dirtyAll = true;
}

static void refresh(bool all)
{
    if (!SC) return;
    resolve();
    for (int fi = 0; fi < NFACES; fi++)
        for (int si = 0; si < FACES[fi].n; si++) {
            slotc_t *c = &SC[fi * 3 + si];
            bool want = all || dirtyAll || !c->have;
            for (int k = 0; !want && k < ndirty && c->prov >= 0; k++) want = !strcmp(reg[c->prov].p->id, dirtyId[k]);
            if (want) query(fi, si);
        }
    dirtyAll = false; ndirty = 0;
}

/// m:ss under an hour, 1h15 from an hour (faces.js fmtShortTime).
static void fmt_short(char *b, size_t n, int s)
{
    char t[32];
    if (s < 0) s = 0;
    if (s > 359999) s = 359999;                                  // 99h59 at most: it always fits
    if (s >= 3600) snprintf(t, sizeof t, "%dh%02d", s / 3600, s % 3600 / 60);
    else snprintf(t, sizeof t, "%d:%02d", s / 60, s % 60);
    size_t l = strnlen(t, n - 1);
    memcpy(b, t, l); b[l] = 0;
}
void fig_comp_time(char *text12, int seconds) { fmt_short(text12, 12, seconds); }

/// The data as it stands now: expired → NO_DATA (the icon or image stays, as the placeholder); a countdown's or
/// count-up's text and value from the clock, in whole seconds (so it changes once a second).
static void effective(const fig_comp_data_t *d, fig_comp_data_t *e)
{
    *e = *d;
    double now = fig_now();
    if (e->type != FIG_COMP_EMPTY && ((d->valid_until > 0 && now >= d->valid_until) || (d->valid_from > 0 && now < d->valid_from)))
        e->type = FIG_COMP_NO_DATA;
    if (e->type != FIG_COMP_SHORT_TEXT && e->type != FIG_COMP_RANGED_VALUE) return;
    int secs = -1;
    if (d->count_to != 0) { double r = d->count_to - now; secs = r > 0 ? (int)ceil(r) : 0; }
    else if (d->count_from != 0) { double r = now - d->count_from; secs = r > 0 ? (int)r : 0; }
    if (secs < 0) return;
    if (!d->text[0]) fmt_short(e->text, sizeof e->text, secs);
    if (e->type == FIG_COMP_RANGED_VALUE) e->value = (float)secs;
}

// ===== ongoing activities (the OS's, on every face at 6 o'clock) =====
// A handle is the slot and its generation (slot | seq << 4): a handle whose activity ended or timed out (and whose slot
// another app took since) does nothing.

#define NONGOING 4
typedef struct {
    bool on;
    const fig_app_t *app;
    fig_ongoing_t o;
    char status[48], same[32];
    double started, updated;
    uint32_t seq;
} og_t;
static og_t *ogp;                  // [NONGOING], PSRAM
#define og ogp
static bool og_ready(void) { if (!ogp) ogp = heap_caps_calloc(NONGOING, sizeof *ogp, MALLOC_CAP_SPIRAM); return ogp != NULL; }
static uint32_t ogSeq;
static fig_spring_t ogScale;
static const fig_app_t *ogShown;   // the app whose chip shows (the chip scales in and out between them)
static og_t ogSnap;                // what the chip showed last (drawn while it scales out after its activity ended)
static bool ogSnapOn;

static int og_slot(int h)
{
    if (!ogp || h < 0) return -1;
    int i = h & 15;
    return i < NONGOING && og[i].on && og[i].seq == (uint32_t)h >> 4 ? i : -1;
}
static float quant(float p) { return p < 0 ? -1 : roundf(fminf(p, 1) * 360) / 360; }   // ½° steps: no new frame each frame

int fig_ongoing_start(const fig_app_t *app, const fig_ongoing_t *o)
{
    if (!app || !o || !og_ready()) return -1;
    int h = -1;
    for (int i = 0; i < NONGOING; i++) if (!og[i].on) { h = i; break; }
    if (h < 0) return -1;
    og_t *e = &og[h];
    memset(e, 0, sizeof *e);
    e->o = *o;
    e->on = true; e->app = app;
    e->o.progress = quant(e->o.progress);
    snprintf(e->status, sizeof e->status, "%s", o->status ? o->status : "");
    snprintf(e->same, sizeof e->same, "%s", o->same_as ? o->same_as : "");
    e->o.status = e->status; e->o.same_as = e->same[0] ? e->same : NULL;
    e->started = e->updated = fig_now();
    e->seq = ++ogSeq & 0x0FFFFFFF;
    return (int)(h | e->seq << 4);
}
void fig_ongoing_update(int h, float progress, const char *status)
{
    int i = og_slot(h);
    if (i < 0) return;
    og[i].o.progress = quant(progress);
    if (status) snprintf(og[i].status, sizeof og[i].status, "%s", status);
    og[i].updated = fig_now();
}
void fig_ongoing_end(int h) { int i = og_slot(h); if (i >= 0) og[i].on = false; }
float fig_ongoing_progress(const fig_app_t *app, bool *has)
{
    int best = -1;
    for (int i = 0; ogp && i < NONGOING; i++) if (og[i].on && og[i].app == app && (best < 0 || og[i].seq > og[best].seq)) best = i;
    if (has) *has = best >= 0;
    return best >= 0 ? og[best].o.progress : -1;
}

/// Whether a face shows the activity already (a slot with its provider's data, any of the app's when it names none;
/// or the app's hero): it isn't repeated there.
static bool face_shows(int fi, const og_t *e)
{
    for (int si = 0; si < FACES[fi].n; si++) {
        const slotc_t *c = &SC[fi * 3 + si];
        if (c->prov < 0 || c->d.type == FIG_COMP_EMPTY) continue;
        if (e->same[0] ? !strcmp(reg[c->prov].p->id, e->same) : reg[c->prov].app == e->app) return true;
    }
    return FACES[fi].hero && heroId[fi][0] && e->app && !strcmp(heroId[fi], e->app->id);
}
/// The activity a face shows: the most recent one it doesn't show already (−1: none). (A pure read: timeouts are
/// fig__face_step's.)
static int ongoing_for(int fi)
{
    int best = -1;
    if (!ogp) return -1;
    for (int i = 0; i < NONGOING; i++) {
        if (!og[i].on || face_shows(fi, &og[i])) continue;
        if (best < 0 || og[i].seq > og[best].seq) best = i;
    }
    return best;
}
static void ongoing_timeouts(void)
{
    double now = fig_now();
    for (int i = 0; ogp && i < NONGOING; i++)
        if (og[i].on && now - og[i].updated > (og[i].o.timeout_s ? og[i].o.timeout_s : 600)) og[i].on = false;
}

// ===== motion state =====

typedef struct { char cur[8], old[8]; fig_spring_t p; bool rolling; } roll_t;
static struct {
    bool inited;
    roll_t roll[2];                // the time (Bold: the hour), Bold's minutes
    int lastMin;
    double secT;                   // the slots are asked again every second
    // wake: the time from 0.94, the slots from 0.8 one after another (fading), the hero from 0.9
    bool waking;
    float wakeT;
    fig_spring_t wk[5];
    bool wkOn[5];
    int pressedSlot;
} *Mp;                             // PSRAM (internal RAM is the network's)
#define M (*Mp)

static bool slot_filled(int fi, int si)
{
    fig_comp_data_t D;
    effective(&SC[fi * 3 + si].d, &D);
    return D.type != FIG_COMP_EMPTY;
}

/// Where a circle slot sits now. Circles in one row (the same y, on a face without a hero) are laid out symmetrically
/// by how many are filled: one in the middle, two either side of it, three left, middle and right, at the row's pitch.
/// An empty slot keeps the full row's place.
static float slot_x(int fi, int si)
{
    const face_t *F = &FACES[fi];
    const slot_t *s = &F->s[si];
    if (s->shape != SH_CIRCLE || F->hero || !slot_filled(fi, si)) return s->x;
    float lo = 1e9f, hi = -1e9f;
    int n = 0, k = 0, rank = 0;
    for (int j = 0; j < F->n; j++) {
        const slot_t *t = &F->s[j];
        if (t->shape != SH_CIRCLE || t->y != s->y) continue;
        n++; lo = fminf(lo, t->x); hi = fmaxf(hi, t->x);
        if (slot_filled(fi, j)) { if (t->x < s->x) rank++; k++; }
    }
    if (n < 2 || k < 1) return s->x;
    float pitch = (hi - lo) / (n - 1);
    return C + pitch * (rank - (k - 1) / 2.0f);
}

static void init(void)
{
    if (Mp) return;
    Mp = heap_caps_calloc(1, sizeof *Mp, MALLOC_CAP_SPIRAM);
    if (!Mp) return;
    M.inited = true;
    SC = heap_caps_calloc(NFACES * 3, sizeof(slotc_t), MALLOC_CAP_SPIRAM);
    for (int i = 0; SC && i < NFACES * 3; i++) {
        fig_spring_init(&SC[i].arc, 0, FIG_SPRING_WEAR_EXPRESSIVE_DEFAULT_SPATIAL, 0.001f);
        fig_spring_init(&SC[i].pop, 1, FIG_SPRING_WEAR_EXPRESSIVE_FAST_SPATIAL, 0.001f);
        SC[i].prov = -1;
    }
    fig_spring_init(&ogScale, 0, FIG_SPRING_WEAR_EXPRESSIVE_DEFAULT_SPATIAL, 0.001f);
    for (int i = 0; i < 2; i++) fig_spring_init(&M.roll[i].p, 1, FIG_SPRING_WEAR_SLOW_EFFECTS, 0.002f);
    M.lastMin = -1; M.pressedSlot = -1;
    colours();
    refresh(true);
}

// ===== drawing helpers =====

/// A text layer fitted into max_w: the first size of sizes (px, largest first) that fits, else the last one ellipsized.
static const fig_text_layer_t *fit_layer(const fig_text_style_t *base, const float *sizes, int n, const char *s, float max_w, fig_text_style_t *used)
{
    for (int i = 0; i < n; i++) {
        fig_text_style_t st = fig_text_scaled(base, sizes[i] / base->size);
        if (fig_text_width(&st, s) <= max_w || i == n - 1) {
            if (used) *used = st;
            if (fig_text_width(&st, s) <= max_w) return fig_text_layer(&st, s, 0, 1, FIG_TEXT_LEFT);
            return fig_text_layer(&st, s, max_w, 1, FIG_TEXT_CENTER);   // the smallest still too wide: ellipsized
        }
    }
    return NULL;
}
/// Where a style's digits sit in its line box (ink top and height of "0"), to centre numbers on a point.
static void digit_box(const fig_text_style_t *st, float *top, float *h)
{
    const fig_text_layer_t *z = fig_text_layer(st, "0", 0, 1, FIG_TEXT_LEFT);
    *top = z ? z->oy : st->size * 0.2f; *h = z ? z->h : st->size * 0.7f;
}
/// A layer centred on (cx, cy): horizontally by its box, vertically by its style's digits.
static void layer_c(const fig_xf_t *f, float a, const fig_text_layer_t *l, const fig_text_style_t *st, float cx, float cy, fig_color_t c)
{
    if (!l) return;
    float dt, dh;
    digit_box(st, &dt, &dh);
    fig_layer(l, f, cx - l->box_w / 2, cy - dt - dh / 2, c, a);
}
static fig_color_t ink_of(const fig_comp_data_t *d) { return d->tint == FIG_TINT_QUIET ? FC[FC_DIM] : d->tint == FIG_TINT_ERROR ? ERR : FC[FC_INK]; }
static fig_color_t accent_of(const fig_comp_data_t *d) { return d->tint == FIG_TINT_ERROR ? ERR : FC[FC_ACCENT]; }

// ===== the renderers (face-model.md §3): content always inside its slot =====

static const float SZ_RANGED[] = { 30, 28, 26, 24, 22, 20, 18, 16 };
static const float SZ_SHORT_ICON[] = { 28, 26, 24, 22, 20 };
static const float SZ_SHORT[] = { 30, 28, 26, 24, 22, 20 };
static const float SZ_SHORT_TITLED[] = { 30, 28, 26, 24 };
static const float SZ_TITLE[] = { 20, 18 };
#define NSZ(a) ((int)(sizeof a / sizeof a[0]))

static void render_circle(const fig_xf_t *f0, float a, float cx, float cy, float d, const fig_comp_data_t *D, slotc_t *anim)
{
    float c = d / 2, inner = d - 30;
    fig_xf_t g = *f0;
    if (fig_spring_moving(&anim->pop)) {                     // a count pops (about the slot's middle)
        float k = anim->pop.value;
        g = fig_xf_in(f0, (fig_xf_t){ k, (cx - C) * (1 - k), (cy - C) * (1 - k) });
    }
    const fig_xf_t *f = &g;
    fig_text_style_t st;
    switch (D->type) {
    case FIG_COMP_EMPTY: return;
    case FIG_COMP_RANGED_VALUE: {
        float r = c - 6, sw = 8, a0 = PI_F / 2 + PI_F / 6, a1 = a0 + PI_F * 5 / 3;
        float fr = clamp01((D->value - D->min) / fmaxf(1e-6f, D->max - D->min));
        if (fig_spring_moving(&anim->arc)) fr = clamp01(anim->arc.value);
        fig_color_t col = accent_of(D);
        fig_gfx_arc(FIG_X(f, cx), FIG_Y(f, cy), r * f->k, sw * f->k, a0, a1, FC[FC_TRACK], a);
        if (fr > 0.004f) fig_gfx_arc(FIG_X(f, cx), FIG_Y(f, cy), r * f->k, sw * f->k, a0, a0 + (a1 - a0) * fr, col, a);
        else fig_circle(f, cx + r * cosf(a0), cy + r * sinf(a0), sw / 2, col, a);
        const fig_text_layer_t *l = fit_layer(&FIG_TYPE_NUMERAL_SMALL, SZ_RANGED, NSZ(SZ_RANGED), D->text, inner - 2, &st);
        layer_c(f, a, l, &st, cx, cy - 2, FC[FC_INK]);
        if (D->icon > 0) fig_icon(f, D->icon, cx, cy + c - 18, 24, col, a);
        return;
    }
    default: break;
    }
    fig_circle(f, cx, cy, c, FC[FC_DISK], a);
    if (D->type == FIG_COMP_NO_DATA) {
        bool ph = D->icon > 0 || D->draw_image;
        if (D->draw_image) D->draw_image(f, a * 0.5f, cx, cy - c + 36 - 15, 30, D->image_ctx);
        else if (D->icon > 0) fig_icon(f, D->icon, cx, cy - 21, 30, FC[FC_DIM], a * 0.5f);
        static const float S30[] = { 30 };
        const fig_text_layer_t *l = fit_layer(&FIG_TYPE_NUMERAL_SMALL, S30, 1, "--", inner, &st);
        layer_c(f, a, l, &st, cx, ph ? cy + 15 : cy, FC[FC_DIM]);
        return;
    }
    if (D->type == FIG_COMP_SMALL_IMAGE) {
        if (D->draw_image) D->draw_image(f, a, cx, cy, d, D->image_ctx);
        else if (D->icon > 0) fig_icon(f, D->icon, cx, cy, d * 0.5f, FC[FC_ACCENT], a);
        return;
    }
    // SHORT_TEXT (or LONG_TEXT's text, shortened: a circle has no room for a line)
    const char *txt = D->type == FIG_COMP_LONG_TEXT ? D->long_text : D->text;
    fig_color_t ink = ink_of(D);
    bool img = D->draw_image != NULL, ic = D->icon > 0;
    if ((img || ic) && !D->title[0]) {
        float isz = img ? roundf(d * 0.4f) : 30;
        float icy = cy - 4 - isz / 2;
        if (img) D->draw_image(f, a, cx, icy, isz, D->image_ctx);
        else fig_icon(f, D->icon, cx, icy, isz, accent_of(D), a);
        const fig_text_layer_t *l = fit_layer(&FIG_TYPE_NUMERAL_SMALL, SZ_SHORT_ICON, NSZ(SZ_SHORT_ICON), txt, inner + 6, &st);
        layer_c(f, a, l, &st, cx, cy + 15, ink);
    } else if ((img || ic) && D->title[0]) {
        if (img) D->draw_image(f, a, cx, cy - 26, 28, D->image_ctx);
        else fig_icon(f, D->icon, cx, cy - 26, 28, FC[FC_ACCENT], a);
        const fig_text_layer_t *l = fit_layer(&FIG_TYPE_NUMERAL_SMALL, SZ_SHORT_TITLED, NSZ(SZ_SHORT_TITLED), txt, inner, &st);
        layer_c(f, a, l, &st, cx, cy + 4, ink);
        l = fit_layer(&FIG_TYPE_TITLE_SMALL, SZ_TITLE, NSZ(SZ_TITLE), D->title, inner, &st);
        layer_c(f, a, l, &st, cx, cy + 27, FC[FC_DIM]);
    } else {
        const fig_text_layer_t *l = fit_layer(&FIG_TYPE_NUMERAL_SMALL, SZ_SHORT, NSZ(SZ_SHORT), txt, inner, &st);
        layer_c(f, a, l, &st, cx, cy, ink);
    }
}

/// Wear's short text with no container: the icon (or image) and one line; returns its width (draw false: measure only).
static float render_inline(const fig_xf_t *f, float a, float x, float cy, float max_w, const fig_comp_data_t *D, float size, bool draw)
{
    if (D->type == FIG_COMP_EMPTY) return 0;
    bool nd = D->type == FIG_COMP_NO_DATA, err = D->tint == FIG_TINT_ERROR;
    bool img = D->draw_image != NULL, ic = D->icon > 0;
    float iw = (img || ic) ? size + 4 : 0, gap = iw ? 6 : 0;
    char txt[64];
    if (nd) snprintf(txt, sizeof txt, "--");
    else if (D->type == FIG_COMP_LONG_TEXT) snprintf(txt, sizeof txt, "%s", D->long_text);
    else if (D->type == FIG_COMP_SMALL_IMAGE) txt[0] = 0;
    else snprintf(txt, sizeof txt, "%s%s%s", D->text, D->title[0] ? " " : "", D->title);
    const float sizes[4] = { size, size - 2, size - 4, size - 6 };
    fig_text_style_t st;
    const fig_text_layer_t *l = txt[0] ? fit_layer(&FIG_TYPE_TITLE_SMALL, sizes, 4, txt, max_w - iw - gap, &st) : NULL;
    float w = iw + (l ? gap + l->box_w : 0);
    if (!draw) return w;
    if (img) D->draw_image(f, a * (nd ? 0.5f : 1), x + iw / 2, cy, iw, D->image_ctx);
    else if (ic) fig_icon(f, D->icon, x + iw / 2, cy, iw, err ? ERR : nd ? FC[FC_DIM] : FC[FC_ACCENT], a);
    if (l) {
        float dt, dh;
        digit_box(&st, &dt, &dh);
        fig_layer(l, f, x + iw + gap, cy - dt - dh / 2, nd || D->tint == FIG_TINT_QUIET ? FC[FC_DIM] : err ? ERR : FC[FC_INK], a);
    }
    return w;
}

/// The Card face's chip: short text in a tonal pill, centred on (cx, cy).
static void render_chip(const fig_xf_t *f, float a, float cx, float cy, float max_w, const fig_comp_data_t *D)
{
    if (D->type == FIG_COMP_EMPTY) return;
    float w = render_inline(f, a, 0, cy, max_w - 32, D, 24, false), cw = 14 + w + 18;
    fig_rrect(f, cx - cw / 2, cy - 22, cw, 44, 22, FC[FC_CHIP], a);
    render_inline(f, a, cx - cw / 2 + 14, cy, max_w - 32, D, 24, true);
}

// ===== the time: one layer per character, so a changed digit rolls (old up and out, new up and in), clipped to its
// line box; the colon tucked in 2 px each side =====

static void time_strings(char *hm, size_t n, char *hh, char *mm)
{
    struct tm tm;
    if (!fig__clock_now(&tm)) { snprintf(hm, n, "--:--"); snprintf(hh, 4, "--"); snprintf(mm, 4, "--"); return; }
    int h = fig__clock_24h() ? tm.tm_hour : tm.tm_hour % 12 ? tm.tm_hour % 12 : 12;
    fig__clock_hm(&tm, hm, n, false);
    snprintf(hh, 4, "%02d", h % 100);               // Bold pads the hour (09 over 41), as Pixel's Bold
    snprintf(mm, 4, "%02d", tm.tm_min % 100);
}

static void roll_set(roll_t *R, const char *s, bool animate)
{
    if (!strcmp(R->cur, s)) return;
    if (animate && strlen(R->cur) == strlen(s) && R->cur[0]) {
        snprintf(R->old, sizeof R->old, "%s", R->cur);
        fig_spring_snap(&R->p, 0); fig_spring_to(&R->p, 1);
        R->rolling = true;
    } else { R->rolling = false; fig_spring_snap(&R->p, 1); }
    snprintf(R->cur, sizeof R->cur, "%s", s);
}

static float char_x(const fig_text_style_t *st, const char *s, int i, float left)
{
    float x = left + fig_text_width_n(st, s, i);
    for (int k = 0; k <= i && s[k]; k++) if (s[k] == ':') x -= k < i ? 4 : 2;
    return x;
}
static float str_w(const fig_text_style_t *st, const char *s)
{
    float w = fig_text_width(st, s);
    for (const char *p = s; *p; p++) if (*p == ':') w -= 4;
    return w;
}

static void draw_time(const fig_xf_t *f, float a, const fig_text_style_t *st, const roll_t *R, float top, fig_color_t col)
{
    const char *s = R->cur;
    // the prototype's line box (CSS: the font's ascent + descent centred in it) puts the baseline lower than Compose's
    // proportional rule (text.h): move the digits to where the layout has them (the roll's clip stays the line box)
    float as = fig_text_ascent(st), de = fig_text_descent(st), base_css = (st->line - as - de) / 2 + as, base = fig_text_baseline(st);
    float clipTop = top;
    top += base_css - base;
    float left = C - str_w(st, s) / 2;
    float p = R->rolling ? R->p.value : 1, dd = roundf(st->size * 0.32f);
    int cy0, cy1;
    gfx_cov_clip_get(&cy0, &cy1);
    int y0 = (int)floorf(FIG_Y(f, clipTop)), y1 = (int)ceilf(FIG_Y(f, clipTop + st->line));
    if (R->rolling) gfx_cov_clip(y0 > cy0 ? y0 : cy0, y1 < cy1 ? y1 : cy1);
    char ch[2] = { 0, 0 };
    for (int i = 0; s[i]; i++) {
        float x = char_x(st, s, i, left);
        ch[0] = s[i];
        bool changed = R->rolling && R->old[i] != s[i];
        if (!changed) { fig_text(st, ch, f, x, top, col, a); continue; }
        char oc[2] = { R->old[i], 0 };
        float ox = char_x(st, R->old, i, C - str_w(st, R->old) / 2);
        fig_text(st, oc, f, ox, top - p * dd, col, a * clamp01(1 - p * 1.6f));
        fig_text(st, ch, f, x, top + (1 - p) * dd, col, a * clamp01(p * 1.4f - 0.2f));
    }
    if (R->rolling) gfx_cov_clip(cy0, cy1);
}

/// The date: the day's name and its number in a tonal chip (as Pixel), centred on the face, its top at top.
static void draw_date(const fig_xf_t *f, float a, float top)
{
    time_t t = time(NULL);
    if (t < FIG_CLOCK_MIN) {                        // no time: the date's place says so, in tertiary (needs you)
        fig_text_style_t st = fig_text_scaled(&FIG_TYPE_TITLE_SMALL, 26.0f / 28);
        const fig_text_layer_t *l = fig_text_layer(&st, TR("Time not set"), 0, 1, FIG_TEXT_LEFT);
        float dt, dh;
        digit_box(&st, &dt, &dh);
        if (l) fig_layer(l, f, C - l->box_w / 2, top + 18 - dt - dh / 2, TER, a);
        return;
    }
    struct tm tm;
    localtime_r(&t, &tm);
    static const char *DAYS[] = { TRN("SUN"), TRN("MON"), TRN("TUE"), TRN("WED"), TRN("THU"), TRN("FRI"), TRN("SAT") };
    char dn[4];
    snprintf(dn, sizeof dn, "%d", tm.tm_mday);
    fig_text_style_t st = fig_text_scaled(&FIG_TYPE_TITLE_SMALL, 26.0f / 28);
    st.tracking = 1;
    const fig_text_layer_t *dl = fig_text_layer(&st, TR(DAYS[tm.tm_wday]), 0, 1, FIG_TEXT_LEFT);
    fig_text_style_t sn = fig_text_scaled(&FIG_TYPE_TITLE_SMALL, 26.0f / 28);
    const fig_text_layer_t *nl = fig_text_layer(&sn, dn, 0, 1, FIG_TEXT_LEFT);
    if (!dl || !nl) return;
    float chipW = nl->box_w + 16, w = dl->box_w + 10 + chipW, x = C - w / 2, cy = top + 18;
    dl = fig_text_layer(&st, TR(DAYS[tm.tm_wday]), 0, 1, FIG_TEXT_LEFT);
    float dt, dh;
    digit_box(&st, &dt, &dh);
    fig_layer(dl, f, x, cy - dt - dh / 2, FC[FC_INK], a);
    fig_rrect(f, x + dl->box_w + 10, top, chipW, 36, 10, FC[FC_CHIP], a);
    nl = fig_text_layer(&sn, dn, 0, 1, FIG_TEXT_LEFT);
    if (nl) fig_layer(nl, f, x + dl->box_w + 10 + 8, cy - dt - dh / 2, FC[FC_ONCHIP], a);
}

// ===== a face, drawn =====

static float wake_k(int i, float from) { return M.waking && M.wkOn[i] ? from + (1 - from) * M.wk[i].value : M.waking ? from : 1; }
static float wake_a(int i) { return M.waking ? clamp01((M.wkOn[i] ? M.wk[i].value : 0) * 1.3f) : 1; }
static fig_xf_t about(const fig_xf_t *f, float k, float px, float py) { return fig_xf_in(f, (fig_xf_t){ k, (px - C) * (1 - k), (py - C) * (1 - k) }); }

static void draw_hero(int fi, const fig_xf_t *f, float a)
{
    const fig_app_t *app = heroId[fi][0] ? hero_app(heroId[fi]) : NULL;
    const fig_face_hero_t *H = hero_of(app);
    if (!H) return;
    fig__set_theme(fig_theme_for_seed(fig_app_seed(app)));
    // its box only (shapes and text clipped to it)
    float x0 = FIG_X(f, HERO_X), y0 = FIG_Y(f, HERO_Y), x1 = FIG_X(f, HERO_X + HERO_W), y1 = FIG_Y(f, HERO_Y + HERO_H);
    if (H->draw) {
        // still only when the app says so (the hero draws its app's state now, whatever the face's own motion does; a
        // token for a moving hero skipped frames while it moved)
        bool still = H->animating && !H->animating();
        int cy0, cy1;
        gfx_cov_clip_get(&cy0, &cy1);
        shape_clip((int)floorf(x0), (int)floorf(y0), (int)ceilf(x1), (int)ceilf(y1));
        gfx_cov_clip((int)floorf(y0) > cy0 ? (int)floorf(y0) : cy0, (int)ceilf(y1) < cy1 ? (int)ceilf(y1) : cy1);
        FIG_SEM({ char nm[40]; snprintf(nm, sizeof nm, "the hero of %s", app->id); host_sem_box_push(nm, x0, y0, x1, y1); });
        if (still) {
            // still: a token stands for it in the frame's hash, so an unchanged hero doesn't make every frame new
            const float v[6] = { x0, y0, x1, y1, a, (float)(heroVer & 0xFFFFFF) };
            gfx_hash_f(140, v, 6);
            gfx_hash_bytes(&app, sizeof app);                       // (the user may give the box to another app)
            gfx_hash_hold(true);
            if (!gfx_probing()) H->draw(f, a, HERO_X, HERO_Y, HERO_W, HERO_H);
            gfx_hash_hold(false);
        } else H->draw(f, a, HERO_X, HERO_Y, HERO_W, HERO_H);
        FIG_SEM(host_sem_box_pop());
        shape_clip_reset();
        gfx_cov_clip(cy0, cy1);
    }
    int tint = FIG_TINT_NORMAL;
    const char *cap = H->caption ? H->caption(&tint) : NULL;
    fig__set_theme(NULL);
    if (cap && cap[0]) {
        static const float SZ[] = { 24, 22, 20 };
        fig_text_style_t st;
        const fig_text_layer_t *l = fit_layer(&FIG_TYPE_TITLE_SMALL, SZ, 3, cap, 280, &st);   // (under the circles: wider than the box)
        if (l) fig_layer(l, f, C - l->box_w / 2, HERO_CAP_Y, tint == FIG_TINT_ATTENTION ? TER : tint == FIG_TINT_ERROR ? ERR : FC[FC_DIM], a);
    }
}

static float ongoing_y(int fi) { return fi == F_TALL ? 44 : 428; }       // (at 12 on Tall: its values have their names at 6)
static void draw_ongoing(int fi, const fig_xf_t *f, float a)
{
    int i = ongoing_for(fi);
    const og_t *e = i >= 0 ? &og[i] : NULL;
    const float k = ogScale.value;
    if (!e && ogSnapOn && fig_spring_moving(&ogScale)) e = &ogSnap;             // scaling out after it ended
    if (!e || k <= 0.01f) return;
    const float cx = C, cy = ongoing_y(fi);
    fig_xf_t g = about(f, k, cx, cy);
    const fig_theme_t *th = fig_theme_for_seed(fig_app_seed(e->app));
    fig_circle(&g, cx, cy, 18, FC[FC_DISK2], a);
    if (e->o.draw_icon) { fig__set_theme(th); e->o.draw_icon(&g, a, cx, cy, 36); fig__set_theme(NULL); }
    else if (e->o.icon <= 0 && e->app->icon_image) fig_app_icon(&g, a, e->app, cx, cy, 36);   // no icon of its own: the app's
    else fig_icon(&g, e->o.icon > 0 ? e->o.icon : FIG_ICON_PLAY, cx, cy, 22, FC[FC_ACCENT], a);
    float p = e->o.progress;
    if (p < 0) {
        float t = (float)fmod(fig_now(), 1000.0), an = t * 4.2f, len = 1.4f + 0.6f * sinf(t * 2.1f);
        fig_gfx_arc(FIG_X(&g, cx), FIG_Y(&g, cy), 23 * g.k, 4 * g.k, an, an + len, FC[FC_ACCENT], a);
    } else {
        fig_gfx_arc(FIG_X(&g, cx), FIG_Y(&g, cy), 23 * g.k, 4 * g.k, 0, 2 * PI_F, FC[FC_TRACK], a);
        fig_gfx_arc(FIG_X(&g, cx), FIG_Y(&g, cy), 23 * g.k, 4 * g.k, -PI_F / 2, -PI_F / 2 + 2 * PI_F * fmaxf(0.001f, fminf(0.999f, p)), FC[FC_ACCENT], a);
    }
}

/// The face through f at a, with its motion (the roll, the wake, the pops, the chip's scale).
static void draw_face(int fi, const fig_xf_t *f, float a)
{
    colours();
    const face_t *F = &FACES[fi];
    const roll_t *R0 = &M.roll[0], *R1 = &M.roll[1];
    const float tk = wake_k(0, 0.94f);
    bool known = fig__clock_known();
    fig_color_t ink = known ? FC[FC_INK] : FC[FC_DIM], bold = known ? FC[FC_BOLD] : FC[FC_DIM];
    switch (fi) {
    case F_TALL: {
        fig_xf_t g = about(f, tk, C, C);
        fig__tall_draw(&g, a, &(tall_colours_t){ FC[FC_INK], FC[FC_ACCENT], FC[FC_DIM], TER });
        break;
    }
    case F_MODULAR: {
        fig_xf_t g = about(f, tk, C, 167);
        draw_date(&g, a, 62);
        draw_time(&g, a, &FIG_TYPE_FACE_MODULAR, R0, 100, ink);
        break;
    }
    case F_BOLD: {
        fig_xf_t g = about(f, tk, C, 233);
        draw_time(&g, a, &FIG_TYPE_FACE_BOLD, R0, 24, bold);
        draw_time(&g, a, &FIG_TYPE_FACE_BOLD, R1, 250, bold);
        break;
    }
    case F_COMPANION: {
        fig_xf_t g = about(f, tk, C, 143);
        draw_date(&g, a, 58);
        draw_time(&g, a, &FIG_TYPE_FACE_COMPANION, R0, 84, ink);
        break;
    }
    case F_CARD: {
        fig_xf_t g = about(f, tk, C, 188);
        fig_rrect(&g, 75, 88, 316, 200, 60, FC[FC_DISK], a);
        draw_date(&g, a, 102);
        draw_time(&g, a, &FIG_TYPE_FACE_CARD, R0, 136, ink);
        break;
    }
    }
    // the slots
    for (int si = 0; si < F->n; si++) {
        const slot_t *s = &F->s[si];
        slotc_t *c = &SC[fi * 3 + si];
        fig_comp_data_t D;
        effective(&c->d, &D);
        const float sk = wake_k(1 + si, 0.8f), sa = a * wake_a(1 + si);
        if (sa <= 0.004f) continue;
        if (s->shape == SH_CIRCLE) {
            float sx = slot_x(fi, si);
            fig_xf_t g = about(f, sk, sx, s->y);
            render_circle(&g, sa, sx, s->y, s->d, &D, c);
            if (M.pressedSlot == si && D.type != FIG_COMP_EMPTY) fig_circle(&g, sx, s->y, s->d / 2, FC[FC_INK], sa * FIG_STATE_PRESSED);
        } else if (s->shape == SH_CHIP) {
            fig_xf_t g = about(f, sk, s->x, s->y);
            render_chip(&g, sa, s->x, s->y, s->d, &D);
        }
        // (Bold's inline slot: with its date row, below)
    }
    if (fi == F_BOLD) {
        // the middle row: the date and the slot, centred together (22 px apart)
        time_t t = time(NULL);
        struct tm tm;
        localtime_r(&t, &tm);
        static const char *DAYS[] = { TRN("SUN"), TRN("MON"), TRN("TUE"), TRN("WED"), TRN("THU"), TRN("FRI"), TRN("SAT") };
        char ds[32] = "";
        if (t >= FIG_CLOCK_MIN) snprintf(ds, sizeof ds, "%s %d", TR(DAYS[tm.tm_wday]), tm.tm_mday);
        else snprintf(ds, sizeof ds, "%s", TR("TIME NOT SET"));      // (in tertiary: needs you)
        fig_text_style_t st = FIG_TYPE_TITLE_MEDIUM;
        st.tracking = 1;
        const fig_text_layer_t *dl = ds[0] ? fig_text_layer(&st, ds, 0, 1, FIG_TEXT_LEFT) : NULL;
        fig_comp_data_t D;
        effective(&SC[fi * 3].d, &D);
        float sw = render_inline(f, a, 0, 227, 150, &D, 28, false), dw = dl ? dl->box_w : 0;
        float w = dw + (sw > 0 && dw > 0 ? 22 : 0) + sw, x = C - w / 2;
        if (dl) {
            float dt, dh;
            digit_box(&st, &dt, &dh);
            dl = fig_text_layer(&st, ds, 0, 1, FIG_TEXT_LEFT);
            fig_layer(dl, f, x, 227 - dt - dh / 2, t >= FIG_CLOCK_MIN ? FC[FC_INK] : TER, a);
        }
        const float sk = wake_k(1, 0.8f), sa = a * wake_a(1);
        fig_xf_t g = about(f, sk, x + w - sw / 2, 227);
        if (sw > 0) render_inline(&g, sa, x + w - sw, 227, 150, &D, 28, true);
    }
    if (F->hero) {
        const float hk = wake_k(4, 0.9f);
        fig_xf_t g = about(f, hk, HERO_X + HERO_W / 2, HERO_Y + HERO_H / 2);
        draw_hero(fi, &g, a);
    }
    // the OS's layer: the unread dot at 9 o'clock, the ongoing activity at 6 (Tall: both at 12)
    if (fig_notes_unread() > 0) {
        if (fi == F_TALL) fig_circle(f, ongoing_for(fi) >= 0 ? C + 44 : C, ongoing_y(fi), 6, TER, a);      // (its figures reach 9 o'clock)
        else fig_circle(f, 16, C, 6, TER, a);
    }
    draw_ongoing(fi, f, a);
}

// ===== the screen's part (home.c calls these for the face page) =====

void fig__face_draw(const fig_xf_t *f, float a)
{
    init();
    if (!SC) return;
    float dx, dy;
    fig__screen_drift(&dx, &dy);
    const fig_xf_t g = fig_xf_in(f, (fig_xf_t){ 1, dx, dy });
    draw_face(curFace, &g, a);
}

void fig__face_step(float dt, bool visible)
{
    init();
    if (!SC) return;
    // the minute: the digits roll (on the face that shows)
    char hm[8], hh[4], mm[4];
    time_strings(hm, sizeof hm, hh, mm);
    if (curFace == F_TALL) fig__tall_step(dt, visible);
    roll_set(&M.roll[0], curFace == F_BOLD ? hh : hm, visible && M.roll[0].cur[0]);
    roll_set(&M.roll[1], mm, visible && M.roll[1].cur[0]);
    for (int i = 0; i < 2; i++) if (M.roll[i].rolling && !fig_spring_step(&M.roll[i].p, dt)) M.roll[i].rolling = false;
    // the slots: asked again when a provider says so, once a second, and when the minute changes
    time_t t = time(NULL);
    int minute = (int)(t / 60);
    double now = fig_now();
    bool tick = now - M.secT >= 5;
    if (tick) M.secT = now;
    if (minute != M.lastMin) { M.lastMin = minute; dirtyAll = true; }
    if (dirtyAll || ndirty) refresh(false);
    // the shown face asked again every 5 s: providers that never say they changed (the battery's level) stay current; a
    // slot past its valid_until is asked once more before it shows "--" (Wear asks again at expiry), so a provider that
    // extends its validity needs no call of its own
    for (int si = 0; si < FACES[curFace].n; si++) {
        slotc_t *c = &SC[curFace * 3 + si];
        bool expired = c->d.valid_until > 0 && now >= c->d.valid_until && !c->expiredAsked;
        if (tick || expired) { query(curFace, si); c->expiredAsked = expired && c->d.valid_until > 0 && now >= c->d.valid_until; }
    }
    for (int si = 0; si < FACES[curFace].n; si++) { slotc_t *c = &SC[curFace * 3 + si]; fig_spring_step(&c->arc, dt); fig_spring_step(&c->pop, dt); }
    // the ongoing chip: scales in for a new one, out when it ends (drawn from a snapshot while it goes)
    ongoing_timeouts();
    int oi = ongoing_for(curFace);
    const fig_app_t *oa = oi >= 0 ? og[oi].app : NULL;
    if (oa != ogShown) {
        if (oi >= 0) { fig_spring_to(&ogScale, 1); if (!visible) fig_spring_snap(&ogScale, 1); }
        else { fig_spring_to(&ogScale, 0); if (!visible) fig_spring_snap(&ogScale, 0); }
        ogShown = oa;
    }
    if (oi >= 0) { ogSnap = og[oi]; ogSnapOn = true; }
    fig_spring_step(&ogScale, dt);
    // wake
    if (M.waking) {
        M.wakeT += dt;
        static const float DELAY[5] = { 0, 0.06f, 0.105f, 0.15f, 0.04f };
        bool any = false;
        for (int i = 0; i < 5; i++) {
            if (!M.wkOn[i] && M.wakeT >= DELAY[i]) { M.wkOn[i] = true; fig_spring_init(&M.wk[i], 0, FIG_SPRING_WEAR_STANDARD_DEFAULT_SPATIAL, 0.001f); fig_spring_to(&M.wk[i], 1); }
            if (!M.wkOn[i]) any = true;
            else if (fig_spring_step(&M.wk[i], dt)) any = true;
        }
        if (!any) M.waking = false;
    }
}

void fig__face_wake(void)
{
    init();
    if (fig_nav_top() != fig_nav_root() || fig__home_page() != FIG_PAGE_FACE) return;
    M.waking = true; M.wakeT = 0;
    memset(M.wkOn, 0, sizeof M.wkOn);
}

bool fig__face_is_tall(void) { return curFace == F_TALL; }

static void set_face(int fi)
{
    if (fi == curFace) return;
    curFace = fi;
    M.roll[0].cur[0] = M.roll[1].cur[0] = 0;          // the new face's time, without a roll
    dirtyAll = true;
}

// the slot under a point of the face as it shows (slot index, 3: the hero, −1: none)
static int slot_at(int fi, float x, float y)
{
    const face_t *F = &FACES[fi];
    for (int si = 0; si < F->n; si++) {
        const slot_t *s = &F->s[si];
        float hw, hh, sx = slot_x(fi, si);
        if (s->shape == SH_CIRCLE) hw = hh = s->d / 2 + 14;
        else { hw = s->d / 2 + 14; hh = 34; if (s->shape == SH_INLINE) { sx = C; hw = 140; } }
        if (fabsf(x - sx) < hw && fabsf(y - s->y) < hh) return si;
    }
    if (F->hero && x > HERO_X && x < HERO_X + HERO_W && y > HERO_Y && y < HERO_Y + HERO_H + 36) return 3;
    return -1;
}

static void open_slot(int fi, int si, float x, float y)
{
    slotc_t *c = &SC[fi * 3 + si];
    fig_comp_data_t D;
    effective(&c->d, &D);
    if (D.type == FIG_COMP_EMPTY || c->prov < 0) return;
    const reg_t *r = &reg[c->prov];
    fig_sfx(FIG_SFX_CLICK);
    if (D.on_tap) { D.on_tap(D.tap_ctx); return; }
    if (r->p->on_tap) { r->p->on_tap(); return; }
    if (r->app && r->app->on_open) { const slot_t *s = &FACES[fi].s[si]; fig_nav_open_from(s->shape == SH_INLINE ? x : slot_x(fi, si), s->y, s->shape == SH_CIRCLE ? s->d / 2 : 30); r->app->on_open(); }
}

bool fig__face_tap(float x, float y)
{
    init();
    float dx, dy;
    fig__screen_drift(&dx, &dy);
    x -= dx; y -= dy;                                           // (as it's drawn)
    int si = slot_at(curFace, x, y);
    if (si == 3) {
        const fig_app_t *app = heroId[curFace][0] ? hero_app(heroId[curFace]) : NULL;
        const fig_face_hero_t *H = hero_of(app);
        if (!H) return false;
        fig_sfx(FIG_SFX_CLICK);
        if (H->on_tap) H->on_tap();
        else if (app->on_open) { fig_nav_open_from(HERO_X + HERO_W / 2, HERO_Y + HERO_H / 2, 70); app->on_open(); }
        return true;
    }
    if (si >= 0) {
        const slot_t *s = &FACES[curFace].s[si];
        // circles: only on the disc (the slot's box corners are the face's)
        if (s->shape == SH_CIRCLE && hypotf(x - slot_x(curFace, si), y - s->y) > s->d / 2 + 8) return false;
        fig_comp_data_t D;
        effective(&SC[curFace * 3 + si].d, &D);
        if (D.type == FIG_COMP_EMPTY) return false;
        open_slot(curFace, si, x, y);
        return true;
    }
    int oi = ongoing_for(curFace);
    if (oi >= 0 && hypotf(x - C, y - ongoing_y(curFace)) < 40) {
        fig_sfx(FIG_SFX_CLICK);
        if (og[oi].o.on_tap) og[oi].o.on_tap();
        else if (og[oi].app->on_open) { fig_nav_open_from(C, ongoing_y(curFace), 18); og[oi].app->on_open(); }
        return true;
    }
    if (!fig__clock_known()) {                                   // no time: the face says so, and a tap sets it
        extern const fig_screen_t FIG_SCREEN_DATETIME;
        fig_sfx(FIG_SFX_CLICK);
        fig_nav_push(&FIG_SCREEN_DATETIME, FIG_ENTER_PUSH);
        return true;
    }
    if (curFace == F_TALL && fig__tall_next()) { fig_sfx(FIG_SFX_CLICK); return true; }
    return false;
}

void fig__face_press(float x, float y, bool down)
{
    init();
    M.pressedSlot = -1;
    if (!down) return;
    float dx, dy;
    fig__screen_drift(&dx, &dy);
    x -= dx; y -= dy;
    const int si = slot_at(curFace, x, y);
    if (si < 0 || si == 3) return;
    const slot_t *s = &FACES[curFace].s[si];
    if (s->shape == SH_CIRCLE && hypotf(x - s->x, y - s->y) <= s->d / 2 + 8) M.pressedSlot = si;
}

/// The slots' choices read from the settings again (after a console "set fc.…").
void fig__face_reload(void) { fig__tall_reload(); asgVer = (uint32_t)-1; dirtyAll = true; heroVer++; }

/// The console's "face CODE" (tl, md, bd, co, cd): that face, until the next start (the scenarios play them all).
void fig__face_set(const char *code)
{
    init();
    for (int i = 0; i < NFACES; i++) if (!strcmp(code, FACES[i].code)) set_face(i);
}
