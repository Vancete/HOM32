// The Tall face (design/os/face-model.md §2, "Tall"): the time in narrow figures as tall as the glass allows, its colon
// beating once a second. It can take turns with values the user picks: the date, how many lights are on, a device's
// temperature or humidity, the weather outside. Each shows for a few seconds under its name, the time again after each. A page's figures roll
// out upward and the next one's in from below, one after another; on the minute only those that changed.
//
// The settings: face.show, the values in their order ("date,lights,weather,t:<device>,h:<device>"), and face.every, seconds.
#include "sem.h"
#include "tall.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "esp_heap_caps.h"
#include "fig_clock.h"
#include "fig_os.h"
#include "gfx.h"
#include "settings.h"
#include "../hub/hub.h"
#include "../hub/weather.h"

#define C FIG_REF_C
#define TEXT 12                          // a value's bytes ("-10.5°")
#define CHARS 8
#define VALUES 8                         // that can take turns with the time
#define EVERY_S 5
#define LABEL_W (FIG_GLASS_CORNER ? 400.0f : 330.0f)
static const int EVERY[] = { 5, 10, 30 };

static inline float clamp01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }

// ----- the figures -----

/// The round glass has less room at the figures' corners.
static fig_text_style_t figures(void) { return fig_text_scaled(&FIG_TYPE_FACE_TALL, FIG_GLASS_CORNER ? 1.0f : 0.85f); }
#define ROOM (FIG_GLASS_CORNER ? 440.0f : 374.0f)          // px across, for a value

/// The bytes of the character at s (a "°" has two).
static int bytes_at(const char *s) { return !*s ? 0 : ((uint8_t)*s & 0xE0) == 0xC0 && s[1] ? 2 : 1; }
/// The colon and the point sit closer to their neighbours than their own sides leave them, a dash further: px on each side.
static float tuck_of(char c) { return c == ':' ? 2 : c == '.' ? 7 : c == '-' ? -11 : 0; }
static float width(const fig_text_style_t *st, const char *s)
{
    float w = fig_text_width(st, s);
    for (; *s; s++) w -= 2 * tuck_of(*s);
    return w;
}
/// Where each character of s starts, centred on the glass: how many.
static int places(const fig_text_style_t *st, const char *s, float x[CHARS], int at[CHARS + 1])
{
    const float left = C - width(st, s) / 2;
    int n = 0, i = 0;
    float tuck = 0;
    for (; s[i] && n < CHARS; i += bytes_at(s + i), n++) {
        tuck += tuck_of(s[i]);
        at[n] = i; x[n] = left + fig_text_width_n(st, s, i) - tuck;
        tuck += tuck_of(s[i]);
    }
    at[n] = i;
    return n;
}
static void ink(const fig_text_style_t *st, const char *ch, float *top, float *h)
{
    const fig_text_layer_t *l = fig_text_layer(st, ch, 0, 1, FIG_TEXT_LEFT);
    *top = l ? l->oy : st->size * 0.2f; *h = l ? l->h : st->size * 0.73f;
}

// ----- the pages: the time, then the values -----

enum { V_DATE = 'd', V_LIGHTS = 'l', V_TEMPERATURE = 't', V_HUMIDITY = 'h', V_WEATHER = 'w' };
typedef struct { char kind, id[24]; } value_t;
typedef struct { char s[TEXT], label[48]; int icon; bool quiet, needs; } page_t;

static struct {
    value_t v[VALUES];
    int n, every;
    int at, last;                        // the page: -1 the time, else v[at]; the last value shown
    double since, stepped;               // the page's start; the last step
    page_t cur, old;
    bool rolling, whole;                 // whole: another page (every figure moves); else the ones that changed
    float t;                             // the roll's clock
    fig_spring_t ch[CHARS], label, colon;
    uint32_t things; time_t sec;         // what cur was made of
    bool dirty;
    uint8_t warm;
} *T;

static bool lights(int *on)
{
    bool any = false;
    *on = 0;
    for (int i = 0; i < fig_things_count(); i++) {
        const fig_thing_t *t = fig_things_at(i);
        if (t->kind != FIG_THING_LIGHT) continue;
        any = true; *on += t->reachable && t->on;
    }
    return any;
}

static void time_page(page_t *p)
{
    struct tm tm;
    memset(p, 0, sizeof *p);
    p->icon = -1;
    if (fig__clock_now(&tm)) { fig__clock_hm(&tm, p->s, sizeof p->s, false); return; }
    snprintf(p->s, sizeof p->s, "--:--"); snprintf(p->label, sizeof p->label, "%s", TR("Time not set"));
    p->quiet = p->needs = true;
}
/// A value's page. False: there is no such thing now (its device left), so it has no turn.
static bool value_page(const value_t *v, page_t *p)
{
    memset(p, 0, sizeof *p);
    p->icon = -1;
    if (v->kind == V_DATE) {
        struct tm tm;
        if (!fig__clock_now(&tm)) return false;
        snprintf(p->s, sizeof p->s, "%d", tm.tm_mday);
        fig__clock_weekday(&tm, p->label, sizeof p->label);
        return true;
    }
    if (v->kind == V_LIGHTS) {
        int on;
        if (!lights(&on)) return false;
        snprintf(p->s, sizeof p->s, "%d", on); snprintf(p->label, sizeof p->label, "%s", on == 1 ? TR("light on") : TR("lights on"));
        p->icon = FIG_ICON_LIGHTBULB;
        return true;
    }
    if (v->kind == V_WEATHER) {
        fig_place_t city;
        const wx_t *k = wx_now();
        if (!wx_city(&city)) return false;
        snprintf(p->label, sizeof p->label, "%s", city.name);
        p->quiet = !wx_fresh();
        p->icon = p->quiet ? FIG_ICON_PARTLY_CLOUDY_DAY : wx_icon(k->code, k->light);
        if (p->quiet) snprintf(p->s, sizeof p->s, "--"); else snprintf(p->s, sizeof p->s, "%d\xC2\xB0", (int)lroundf(k->temp));
        return true;
    }
    const fig_thing_t *t = fig_thing(v->id);
    if (!t) return false;
    const bool warm = v->kind == V_TEMPERATURE;
    snprintf(p->label, sizeof p->label, "%s", t->name);
    p->icon = warm ? FIG_ICON_THERMOSTAT : FIG_ICON_WATER_DROP;
    if (!t->reachable || !(t->has & (warm ? FIG_THING_TEMPERATURE : FIG_THING_HUMIDITY))) { snprintf(p->s, sizeof p->s, "--"); p->quiet = true; return true; }
    if (!warm) { snprintf(p->s, sizeof p->s, "%d%%", (int)lroundf(fminf(fmaxf(t->humidity, 0), 100))); return true; }
    const float c = fminf(fmaxf(t->temperature, -99), 999);
    const fig_text_style_t st = figures();
    snprintf(p->s, sizeof p->s, "%.1f\xC2\xB0", c);
    if (width(&st, p->s) > ROOM) snprintf(p->s, sizeof p->s, "%d\xC2\xB0", (int)lroundf(c));      // (a hard frost: no room for tenths)
    return true;
}
static bool page(int at, page_t *p)
{
    if (at >= 0 && at < T->n) return value_page(&T->v[at], p);
    time_page(p);
    return at < 0;
}

// ----- the settings -----

static void read_settings(void)
{
    char b[VALUES * 28] = "", *next = b;
    T->n = 0;
    settings_get("face.show", b, sizeof b);
    while (T->n < VALUES) {
        char *w = next;
        while (*next && *next != ',') next++;
        const bool more = *next;
        if (more) *next++ = 0;
        value_t *v = &T->v[T->n];
        *v = (value_t){ 0 };
        if (!strcmp(w, "date")) v->kind = V_DATE;
        else if (!strcmp(w, "lights")) v->kind = V_LIGHTS;
        else if (!strcmp(w, "weather")) v->kind = V_WEATHER;
        else if ((w[0] == V_TEMPERATURE || w[0] == V_HUMIDITY) && w[1] == ':' && w[2]) { v->kind = w[0]; snprintf(v->id, sizeof v->id, "%s", w + 2); }
        if (v->kind) T->n++;
        if (!more) break;
    }
    T->every = settings_get("face.every", b, sizeof b) ? atoi(b) : EVERY_S;
    if (T->every < 2 || T->every > 600) T->every = EVERY_S;
    if (T->at >= T->n) T->at = -1;
    T->dirty = true;
}
static void save(void)
{
    char b[VALUES * 28] = "";
    int n = 0;
    for (int i = 0; i < T->n && n < (int)sizeof b - 28; i++) {
        const value_t *v = &T->v[i];
        const char *sep = i ? "," : "";
        const char *word = v->kind == V_DATE ? "date" : v->kind == V_LIGHTS ? "lights" : v->kind == V_WEATHER ? "weather" : NULL;
        if (word) n += snprintf(b + n, sizeof b - n, "%s%s", sep, word);
        else n += snprintf(b + n, sizeof b - n, "%s%c:%s", sep, v->kind, v->id);
    }
    settings_set("face.show", b);
}
static int find(char kind, const char *id)
{
    for (int i = 0; i < T->n; i++) if (T->v[i].kind == kind && !strcmp(T->v[i].id, id)) return i;
    return -1;
}

static bool init(void)
{
    if (T) return true;
    T = heap_caps_calloc(1, sizeof *T, MALLOC_CAP_8BIT);
    if (!T) return false;
    for (int i = 0; i < CHARS; i++) fig_spring_init(&T->ch[i], 1, FIG_SPRING_WEAR_SLOW_EFFECTS, 0.002f);
    fig_spring_init(&T->label, 1, FIG_SPRING_WEAR_SLOW_EFFECTS, 0.004f);
    fig_spring_init(&T->colon, 1, FIG_SPRING_WEAR_FAST_EFFECTS, 0.01f);
    T->at = T->last = -1;
    read_settings();
    time_page(&T->cur);
    return true;
}
void fig__tall_reload(void) { if (T) read_settings(); }

// ----- the motion -----

#define STAGGER 0.035f                   // s from one figure to the next
static void show(const page_t *p, bool whole, bool animate)
{
    const bool same = !strcmp(p->s, T->cur.s);
    if (same && !strcmp(p->label, T->cur.label) && p->icon == T->cur.icon && p->quiet == T->cur.quiet) return;
    T->old = T->cur; T->cur = *p;
    if (strlen(p->s) != strlen(T->old.s)) whole = true;
    T->whole = whole; T->rolling = animate && (whole || !same); T->t = 0;
    for (int i = 0; i < CHARS; i++) fig_spring_snap(&T->ch[i], T->rolling ? 0 : 1);
    fig_spring_snap(&T->label, animate && strcmp(p->label, T->old.label) ? 0 : 1);
    fig_spring_to(&T->label, 1);
}
static void go(int at, bool animate)
{
    page_t p;
    if (!page(at, &p)) return;
    T->at = at; T->since = fig_now();
    if (at >= 0) T->last = at;
    fig_spring_snap(&T->colon, 1);
    show(&p, true, animate);
}
/// The value whose turn comes after i, or -1.
static int after(int i, bool wrap)
{
    page_t p;
    for (int k = 1; k <= T->n; k++) {
        if (!wrap && i + k >= T->n) return -1;
        const int j = (i + k) % T->n;
        if (page(j, &p)) return j;
    }
    return -1;
}
bool fig__tall_next(void)
{
    if (!init() || !T->n) return false;
    const int j = after(T->at, false);
    if (j < 0 && T->at < 0) return false;
    go(j, true);
    return true;
}

void fig__tall_step(float dt, bool visible)
{
    if (!init()) return;
    const double now = fig_now();
    const bool back = now - T->stepped > 0.5;              // (the screen was off, or another page over it)
    T->stepped = now;
    if (!visible || back) {
        if (T->at >= 0 || T->rolling) go(-1, false);
        T->since = now; T->rolling = false;
        fig_spring_snap(&T->colon, 1); fig_spring_snap(&T->label, 1);
    } else if (now - T->since >= T->every && T->n) {
        const int j = T->at < 0 ? after(T->last, true) : -1;
        if (j >= 0 || T->at >= 0) go(j, true); else T->since = now;
    }
    const time_t sec = time(NULL);
    if (T->dirty || sec != T->sec || T->things != fig_things_version()) {
        page_t p;
        T->dirty = false; T->sec = sec; T->things = fig_things_version();
        if (page(T->at, &p)) show(&p, false, visible && !back); else go(-1, visible);
    }
    if (T->rolling) {
        T->t += dt;
        bool any = false;
        for (int i = 0; i < CHARS; i++) {
            if (T->t < i * STAGGER) { any = true; continue; }
            if (T->ch[i].target < 1) fig_spring_to(&T->ch[i], 1);
            any |= fig_spring_step(&T->ch[i], dt);
        }
        T->rolling = any;
    }
    fig_spring_step(&T->label, dt);
    // the colon: half a second there, half a second gone
    fig_spring_to(&T->colon, T->at >= 0 || !visible || !fig__clock_known() || fmod(now - T->since, 1.0) < 0.5 ? 1 : 0);
    fig_spring_step(&T->colon, dt);
#if GFX_BANDS
    // a figure this size takes a while to draw into the glyph store the first time (glyphs.h): one a frame, while all is still
    static const char WARM[][3] = { "0", "1", "2", "3", "4", "5", "6", "7", "8", "9", ":", "-", ".", "%", "\xC2\xB0" };
    if (visible && !T->rolling && T->warm < sizeof WARM / sizeof WARM[0]) {
        const fig_text_style_t st = figures();
        fig_text_layer(&st, WARM[T->warm++], 0, 1, FIG_TEXT_LEFT);
    }
#endif
}

// ----- drawn -----

static void label(const fig_xf_t *f, float a, const page_t *p, float cy, const tall_colours_t *c)
{
    if (!p->label[0] || a <= 0.004f) return;
    const float gap = p->icon > 0 ? FIG_ICON_SIZE_S + FIG_SPACE_XS : 0;
    const fig_text_style_t *st = &FIG_TYPE_TITLE_SMALL;
    const fig_text_layer_t *l = fig_text_layer(st, p->label, 0, 1, FIG_TEXT_LEFT);
    if (l && l->box_w > LABEL_W) l = fig_text_layer(st, p->label, LABEL_W, 1, FIG_TEXT_CENTER);
    if (!l) return;
    const float w = l->box_w, x = C - (w + gap) / 2;
    fig_layer(l, f, x + gap, cy + fig_text_cap_height(st) / 2 - fig_text_baseline(st), p->needs ? c->needs : c->dim, a);
    if (gap) fig_icon(f, p->icon, x + FIG_ICON_SIZE_S / 2, cy, FIG_ICON_SIZE_S, c->accent, a);
}

void fig__tall_draw(const fig_xf_t *f, float a, const tall_colours_t *c)
{
    if (!init()) return;
    const page_t *p = &T->cur;
    const bool rolling = T->rolling;
    const fig_text_style_t st = figures();
    float dt, dh, ct, ch;
    ink(&st, "0", &dt, &dh); ink(&st, ":", &ct, &ch);
    const float top = C - dt - dh / 2, lift = dt + dh / 2 - ct - ch / 2, far = st.size * 0.16f;       // (the colon at the figures' middle; a figure that rolls stays on the glass)
    float x[CHARS], ox[CHARS];
    int at[CHARS + 1], oat[CHARS + 1];
    const int n = places(&st, p->s, x, at), on = rolling ? places(&st, T->old.s, ox, oat) : 0;
    int cy0, cy1;
    gfx_cov_clip_get(&cy0, &cy1);
    const bool under = rolling && !T->whole && p->label[0];                   // (its name stays: nothing over it)
    if (under) { const int y1 = (int)ceilf(FIG_Y(f, C + dh / 2 + FIG_SPACE_S)); gfx_cov_clip(cy0, y1 < cy1 ? y1 : cy1); }
    for (int i = 0; i < n || i < on; i++) {
        char s[3] = "", o[3] = "";
        if (i < n) memcpy(s, p->s + at[i], at[i + 1] - at[i]);
        if (i < on) memcpy(o, T->old.s + oat[i], oat[i + 1] - oat[i]);
        const fig_color_t col = p->quiet ? c->dim : c->ink, ocol = T->old.quiet ? c->dim : c->ink;
        const float sy = top + (s[0] == ':' ? lift : 0), oy = top + (o[0] == ':' ? lift : 0);
        const float beat = s[0] == ':' ? clamp01(T->colon.value) : 1;
        if (!rolling || (!T->whole && !strcmp(s, o))) { if (beat > 0.004f) fig_text(&st, s, f, x[i], sy, col, a * beat); continue; }
        const float k = T->ch[i].value;
        if (o[0]) fig_text(&st, o, f, ox[i], oy - k * far, ocol, a * clamp01(1 - k * 1.6f));
        if (s[0]) fig_text(&st, s, f, x[i], sy + (1 - k) * far, col, a * beat * clamp01(k * 1.4f - 0.2f));
    }
    if (under) gfx_cov_clip(cy0, cy1);
    const float ly = C + dh / 2 + FIG_SPACE_XL, lk = clamp01(T->label.value);
    if (lk < 0.5f) label(f, a * (1 - 2 * lk), &T->old, ly, c);
    else label(f, a * (2 * lk - 1), p, ly, c);
}

// ----- Settings › Clock shows: what takes turns with the time, and how often -----

static hub_rows_t *R;
static uint32_t rowsVer;
#define ROWS_VER (fig_things_version() + wx_version())
enum { ROW_DATE = 1000, ROW_LIGHTS, ROW_WEATHER, ROW_EVERY = 1100 };       // (a device's: its place in the list × 2, + 1 its humidity)

void fig__tall_line(char *out, size_t n)
{
    if (!init() || !T->n) snprintf(out, n, "%s", TR("The time only"));
    else snprintf(out, n, T->n == 1 ? TR("The time and 1 value") : TR("The time and %d values"), T->n);
}
static void row(int tag, int icon, const char *name, const char *sub, bool on)
{
    R->r[hub_row(R, HUB_BUTTON, tag, icon, name, sub)].b.trailing = on ? FIG_TRAIL_SWITCH_ON : FIG_TRAIL_SWITCH_OFF;
}
static void build(bool keep)
{
    if (!init() || !hub_rows_grow(&R, fig_things_count() * 2 + 10)) return;
    rowsVer = ROWS_VER;
    char b[64];
    struct tm tm;
    int on;
    hub_rows_begin(R, TR("Clock shows"));
    if (fig__clock_now(&tm)) fig__clock_day(&tm, b, sizeof b); else snprintf(b, sizeof b, "%s", TR("Time not set"));
    row(ROW_DATE, FIG_ICON_SCHEDULE, TR("Date"), b, find(V_DATE, "") >= 0);
    if (lights(&on)) { snprintf(b, sizeof b, TR("%d now"), on); row(ROW_LIGHTS, FIG_ICON_LIGHTBULB, TR("Lights on"), b, find(V_LIGHTS, "") >= 0); }
    wx_line(b, sizeof b);
    if (wx_city(NULL)) row(ROW_WEATHER, wx_fresh() ? wx_icon(wx_now()->code, wx_now()->light) : FIG_ICON_PARTLY_CLOUDY_DAY, TR("Weather"), b, find(V_WEATHER, "") >= 0);
    else hub_row(R, HUB_BUTTON, ROW_WEATHER, FIG_ICON_PARTLY_CLOUDY_DAY, TR("Weather"), b);         // (its page has the search)
    bool any = false;
    for (int i = 0; i < fig_things_count() && R->n < R->max - 6; i++) {
        const fig_thing_t *t = fig_things_at(i);
        // (after a restart a thermometer says nothing until it next measures: it is there all the same, and so is what was picked)
        const bool warm = find(V_TEMPERATURE, t->id) >= 0, damp = find(V_HUMIDITY, t->id) >= 0;
        if (t->has & FIG_THING_TEMPERATURE) snprintf(b, sizeof b, "%s, %.1f\xC2\xB0", t->name, t->temperature); else snprintf(b, sizeof b, "%s", t->name);
        if (t->has & FIG_THING_TEMPERATURE || warm || t->kind == FIG_THING_CLIMATE) { any = true; row(i * 2, FIG_ICON_THERMOSTAT, TR("Temperature"), b, warm); }
        if (t->has & FIG_THING_HUMIDITY) snprintf(b, sizeof b, "%s, %d %%", t->name, (int)lroundf(t->humidity)); else snprintf(b, sizeof b, "%s", t->name);
        if (t->has & FIG_THING_HUMIDITY || damp) { any = true; row(i * 2 + 1, FIG_ICON_WATER_DROP, TR("Humidity"), b, damp); }
    }
    if (!any) hub_row(R, HUB_NOTE, -1, -1, NULL, TR("A thermometer's values appear here once it has been added."));
    if (T->n) {
        hub_row(R, HUB_SUB, -1, -1, TR("Change every"), NULL);
        for (int i = 0; i < 3; i++) {
            snprintf(b, sizeof b, "%d s", EVERY[i]);
            fig_button_t *k = &R->r[hub_row(R, HUB_BUTTON, ROW_EVERY + i, -1, b, NULL)].b;
            const bool is = T->every == EVERY[i];
            k->kind = is ? FIG_BTN_TONAL : FIG_BTN_CONTAINER; k->trailing = is ? FIG_TRAIL_RADIO_ON : FIG_TRAIL_RADIO_OFF;
        }
    }
    hub_rows_end(R, keep);
}
static void enter(void) { build(false); }
static void step(float dt)
{
    if (!R || rowsVer != ROWS_VER) build(true);
    if (R) fig_list_step(&R->L, dt);
}
static void draw(const fig_xf_t *f, float a) { if (R) fig_list_draw(&R->L, f, a); }
static void press(float x, float y, bool down) { if (R) fig_list_press(&R->L, x, y, down); }
static bool drag(int p, int axis, float dx, float dy, float v) { (void)dx; (void)v; return R && fig_list_drag(&R->L, p, axis, dy); }
/// False: there is no room for it.
static bool toggle(char kind, const char *id)
{
    const int i = find(kind, id);
    if (i >= 0) { memmove(&T->v[i], &T->v[i + 1], (size_t)(T->n - i - 1) * sizeof T->v[0]); T->n--; }
    else if (T->n == VALUES) {
        // (one whose device has left makes room)
        page_t p;
        int k = 0;
        while (k < T->n && (T->v[k].kind == V_DATE || T->v[k].kind == V_LIGHTS || page(k, &p))) k++;
        if (k == T->n) { fig_confirm_show(false, TR("8 values at most"), NULL); return false; }
        memmove(&T->v[k], &T->v[k + 1], (size_t)(T->n - k - 1) * sizeof T->v[0]);
        T->n--;
        return toggle(kind, id);
    } else {
        value_t *v = &T->v[T->n++];
        *v = (value_t){ .kind = kind };
        snprintf(v->id, sizeof v->id, "%s", id);
    }
    T->at = T->last = -1; T->dirty = true;
    save();
    return true;
}
bool fig__tall_has_weather(void) { return init() && find(V_WEATHER, "") >= 0; }
void fig__tall_weather(bool on) { if (init() && fig__tall_has_weather() != on) toggle(V_WEATHER, ""); }
static void tap(float x, float y)
{
    const int k = hub_rows_hit(R, x, y);
    if (k < 0 || !T || rowsVer != ROWS_VER) return;                // (it changed since it was drawn)
    bool did = true;
    if (k == ROW_DATE) did = toggle(V_DATE, "");
    else if (k == ROW_LIGHTS) did = toggle(V_LIGHTS, "");
    else if (k == ROW_WEATHER && !wx_city(NULL)) fig_nav_push(&FIG_SCREEN_WEATHER, FIG_ENTER_PUSH);
    else if (k == ROW_WEATHER) did = toggle(V_WEATHER, "");
    else if (k >= ROW_EVERY) {
        char b[8];
        T->every = EVERY[k - ROW_EVERY];
        snprintf(b, sizeof b, "%d", T->every);
        settings_set("face.every", b);
    } else {
        const fig_thing_t *t = fig_things_at(k / 2);
        did = t && toggle(k & 1 ? V_HUMIDITY : V_TEMPERATURE, t->id);
    }
    if (did) fig_sfx(FIG_SFX_CLICK);
    build(true);
}
void fig__tall_frame(void) { hub_rows_sweep(&R, &FIG_SCREEN_CLOCK_SHOWS); }
const fig_screen_t FIG_SCREEN_CLOCK_SHOWS = { .name = "clock-shows", .time = true, .enter = enter, .step = step, .draw = draw, .press = press, .tap = tap, .drag = drag };
