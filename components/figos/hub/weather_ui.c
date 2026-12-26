// The weather's page (weather.h): the city's name, what it is now, the next days, whether the clock shows it, and another city.
// A row of the devices' list and of Settings opens it. A city is typed on the keyboard, and picked from those of that name.
#include "hub.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "../sys/face.h"
#include "../sys/fig_clock.h"
#include "../sys/keyboard.h"
#include "../sys/tall.h"
#include "weather.h"

#define WAIT_Y 290.0f                    // what turns while something is asked for, under its words
enum { T_CLOCK = 1, T_CITY, T_OFF, T_FOUND = 10 };
static const fig_screen_t CITIES;
static hub_rows_t *R, *Cr;
static uint32_t ver, lang, cVer, cLang;
static long minute;
static bool asked;                       // a name was typed here: the cities' page once the keyboard has gone

// ----- a line of text by its middle, and by its left or right end -----

static float side(const fig_text_style_t *st, const char *s, const fig_xf_t *f, float x, float cy, float most, bool right, fig_color_t c, float a)
{
    const fig_text_layer_t *l = fig_text_layer(st, s, most, 1, FIG_TEXT_LEFT);
    if (!l) return 0;
    const float w = fminf(fig_text_width(st, s), most);
    fig_layer(l, f, right ? x - w : x, cy + fig_text_cap_height(st) / 2 - fig_text_baseline(st), c, a);
    return w;
}
static void degrees(char *b, size_t n, float t) { snprintf(b, n, "%d\xC2\xB0", (int)lroundf(t)); }

/// How many days after today; the first is today while no one has set the clock.
static int ahead(const wx_t *k, int i) { const int today = wx_today(); return today < 0 ? i : (int)k->d[i].date - today; }

// ----- now -----

#define NOW_H 196
#define ICON 76.0f
static void now_card(const fig_xf_t *f, float a, float w, float h, int tag)
{
    (void)tag;
    const wx_t *k = wx_now();
    const fig_theme_t *th = fig_theme();
    char b[60], t[12];
    fig_rrect(f, 0, 0, w, h, FIG_RADIUS_M, th->surfaceContainer, a);
    if (!k) return;
    const float cy = FIG_PAD_SCREEN + ICON / 2, x = FIG_PAD_SCREEN + ICON + FIG_SPACE_L;
    fig_icon(f, wx_icon(k->code, k->light), FIG_PAD_SCREEN + ICON / 2, cy, ICON, th->primary, a);
    degrees(b, sizeof b, k->temp);
    side(&FIG_TYPE_NUMERAL_MEDIUM, b, f, x, cy, w - x, false, wx_fresh() ? th->onSurface : th->onSurfaceVariant, a);
    for (int i = 0; i < k->n; i++) if (ahead(k, i) == 0) {       // today's highest over its lowest
        degrees(t, sizeof t, k->d[i].hi); side(&FIG_TYPE_LABEL_MEDIUM, t, f, w - FIG_PAD_SCREEN, cy - 19, 90, true, th->onSurface, a);
        degrees(t, sizeof t, k->d[i].lo); side(&FIG_TYPE_LABEL_MEDIUM, t, f, w - FIG_PAD_SCREEN, cy + 19, 90, true, th->onSurfaceVariant, a);
    }
    const float y = FIG_PAD_SCREEN + ICON + FIG_SPACE_L + FIG_SPACE_XS;
    side(&FIG_TYPE_TITLE_SMALL, wx_words(k->code, k->light), f, FIG_PAD_SCREEN, y, w - 2 * FIG_PAD_SCREEN, false, th->onSurface, a);
    const float y2 = y + FIG_SPACE_XXL - FIG_SPACE_XS;
    float room = w - 2 * FIG_PAD_SCREEN;
    if (k->humidity >= 0) {              // at the right: a drop and its figure, in no language
        snprintf(b, sizeof b, "%d %%", k->humidity);
        const float hw = side(&FIG_TYPE_BODY_MEDIUM, b, f, w - FIG_PAD_SCREEN, y2, 90, true, th->onSurfaceVariant, a) + FIG_SPACE_XS + FIG_ICON_SIZE_S;
        fig_icon(f, FIG_ICON_WATER_DROP, w - FIG_PAD_SCREEN - hw + FIG_ICON_SIZE_S / 2, y2, FIG_ICON_SIZE_S, th->onSurfaceVariant, a);
        room -= hw + FIG_SPACE_M;
    }
    if (isnan(k->feels)) return;
    degrees(t, sizeof t, k->feels); snprintf(b, sizeof b, TR("Feels like %s"), t);
    side(&FIG_TYPE_BODY_MEDIUM, b, f, FIG_PAD_SCREEN, y2, room, false, th->onSurfaceVariant, a);
}

// ----- the days -----

#define DAY_H 64
static void day_row(const fig_xf_t *f, float a, float w, float h, int tag)
{
    const wx_t *k = wx_now();
    if (!k || tag >= k->n) return;
    const wx_day_t *d = &k->d[tag];
    const fig_theme_t *th = fig_theme();
    const float cy = h / 2;
    char b[12];
    side(&FIG_TYPE_LABEL_SMALL, ahead(k, tag) == 0 ? TR("Today") : fig__clock_day_name((d->date + 4) % 7), f, FIG_SPACE_XS, cy, 152, false, th->onSurface, a);
    fig_icon(f, wx_icon(d->code, true), 180, cy, FIG_ICON_SIZE_M, th->primary, a);
    if (d->rain >= 5) { snprintf(b, sizeof b, "%d%%", d->rain); side(&FIG_TYPE_LABEL_SMALL, b, f, 202, cy, 70, false, th->info, a); }
    degrees(b, sizeof b, d->hi); side(&FIG_TYPE_LABEL_MEDIUM, b, f, w - 82, cy, 80, true, th->onSurface, a);
    degrees(b, sizeof b, d->lo); side(&FIG_TYPE_LABEL_MEDIUM, b, f, w - FIG_SPACE_M, cy, 80, true, th->onSurfaceVariant, a);
}

// ----- the page -----

static void custom(int tag, int h, void (*draw)(const fig_xf_t *, float, float, float, int))
{
    hub_row_t *r = &R->r[hub_row(R, HUB_CUSTOM, tag, -1, NULL, NULL)];
    r->h = (int16_t)h; r->draw = draw;
}
static void build(bool keep)
{
    if (!hub_rows_grow(&R, WX_DAYS + 9)) return;
    fig_place_t p;
    char b[120];
    ver = wx_version(); lang = fig_lang_version();
    if (!wx_city(&p)) {
        hub_rows_begin(R, TR("Weather"));
        hub_row(R, HUB_NOTE, -1, -1, NULL, TR("Pick a city to see its weather here and on the clock. Only the city is sent to Open-Meteo.com."));
        fig_list_footer(&R->L, FIG_ICON_LOCATION, TR("Search"), false);
        hub_rows_end(R, keep);
        return;
    }
    const wx_t *k = wx_now();
    hub_rows_begin(R, p.name);
    if (k) custom(-1, NOW_H, now_card);
    if (wx_why() && !wx_fresh()) R->r[hub_row(R, HUB_CARD, -1, -1, wx_why(), TR("It is asked again by itself."))].b.sub_role = 2;
    else if (!k) {                       // (its first answer: nothing else until it comes)
        hub_row(R, HUB_NOTE, -1, -1, NULL, TR("Getting the weather"));
        hub_rows_end(R, keep);
        return;
    }
    for (int i = 0; k && i < k->n; i++) if (ahead(k, i) >= 0) custom(i, DAY_H, day_row);
    if (fig__face_is_tall()) R->r[hub_row(R, HUB_BUTTON, T_CLOCK, FIG_ICON_SCHEDULE, TR("On the clock"), NULL)].b.trailing = fig__tall_has_weather() ? FIG_TRAIL_SWITCH_ON : FIG_TRAIL_SWITCH_OFF;
    hub_row(R, HUB_BUTTON, T_CITY, FIG_ICON_LOCATION, TR("Another city"), NULL);
    hub_row(R, HUB_BUTTON, T_OFF, FIG_ICON_CLOSE, TR("Remove the weather"), NULL);
    const time_t t = (time_t)wx_when();
    if (t) {
        struct tm tm;
        char hm[12];
        localtime_r(&t, &tm);
        fig__clock_hm(&tm, hm, sizeof hm, true);
        snprintf(b, sizeof b, TR("Weather data by Open-Meteo.com, at %s"), hm);
    } else snprintf(b, sizeof b, "%s", TR("Weather data by Open-Meteo.com"));
    hub_row(R, HUB_NOTE, -1, -1, NULL, b);
    hub_rows_end(R, keep);
}
static void enter(void) { asked = false; wx_poke(); minute = (long)(time(NULL) / 60); build(false); }
static void step(float dt)
{
    const long m = (long)(time(NULL) / 60);                  // (midnight: a day less)
    if (!R || ver != wx_version() || lang != fig_lang_version() || m != minute) { minute = m; build(true); }
    if (asked && fig_nav_showing(&FIG_SCREEN_WEATHER)) { asked = false; fig_nav_push(&CITIES, FIG_ENTER_PUSH); }
    if (R) fig_list_step(&R->L, dt);
}
static void draw(const fig_xf_t *f, float a) { if (R) fig_list_draw(&R->L, f, a); }
static bool getting(void) { return wx_city(NULL) && !wx_now() && !wx_why(); }
static void moving(const fig_xf_t *f, float a) { if (getting()) fig_loading(f, a, FIG_REF_C, WAIT_Y, FIG_LOADING_M, false); }
static bool box(int b[4]) { return getting() && fig_loading_box(FIG_REF_C, WAIT_Y, FIG_LOADING_M, b); }
static void press(float x, float y, bool d) { if (R) fig_list_press(&R->L, x, y, d); }
static bool drag(int p, int axis, float dx, float dy, float v) { (void)dx; (void)v; return R && fig_list_drag(&R->L, p, axis, dy); }

static const char *typed(const char *name, void *ctx)
{
    (void)ctx;
    if (!wx_find(name)) return TR("Busy, try again");
    asked = !fig_nav_has(&CITIES);
    return NULL;
}
static void type_city(void)
{
    const wx_found_t *k = wx_found();
    fig_keyboard_open(&(fig_keyboard_t){ .title = TR("City"), .hint = TR("Name"), .action = TR("Search"), .text = k ? k->name : NULL, .min = 2, .max = 48,
                                         .too_short = TR("Two letters or more"), .submit = typed });
}
static void tap(float x, float y)
{
    const int k = hub_rows_hit(R, x, y);
    if (k != HUB_FOOTER && k < 1) return;
    fig_sfx(FIG_SFX_CLICK);
    if (R && ver != wx_version()) return;                    // (it changed since it was drawn)
    if (k == T_CLOCK) { fig__tall_weather(!fig__tall_has_weather()); build(true); }
    else if (k == T_OFF) { fig__tall_weather(false); wx_off(); }
    else { wx_find_end(); type_city(); }
}
const fig_screen_t FIG_SCREEN_WEATHER = { .name = "weather", .app = &HUB_APP, .time = true, .enter = enter, .step = step, .draw = draw, .draw_moving = moving, .moving_box = box,
                                          .press = press, .tap = tap, .drag = drag };

// ----- the cities of that name -----

static bool waiting(void) { return wx_found() && wx_found()->state == WX_ASKING; }
static void c_build(bool keep)
{
    if (!hub_rows_grow(&Cr, WX_FOUND + 2)) return;
    const wx_found_t *k = wx_found();
    char b[120];
    cVer = wx_version(); cLang = fig_lang_version();
    hub_rows_begin(Cr, TR("City"));
    if (waiting()) { snprintf(b, sizeof b, TR("Looking for %s"), k->name); hub_row(Cr, HUB_NOTE, -1, -1, NULL, b); }
    else {
        if (k && k->state == WX_FAILED) Cr->r[hub_row(Cr, HUB_CARD, -1, -1, TR(k->why), k->offline ? TR("Join it in Settings, then search again.") : TR("Search again in a moment."))].b.sub_role = 2;
        else if (k && !k->n) { snprintf(b, sizeof b, TR("No city called %s. Try it spelled another way."), k->name); hub_row(Cr, HUB_NOTE, -1, -1, NULL, b); }
        else for (int i = 0; k && i < k->n; i++) hub_row(Cr, HUB_BUTTON, T_FOUND + i, -1, k->at[i].p.name, k->at[i].where);
        fig_list_footer(&Cr->L, FIG_ICON_LOCATION, TR("Search"), k && k->n);
    }
    hub_rows_end(Cr, keep);
}
static void c_enter(void) { c_build(false); }
static void c_step(float dt)
{
    if (!Cr || cVer != wx_version() || cLang != fig_lang_version()) c_build(false);
    if (Cr) fig_list_step(&Cr->L, dt);
}
static void c_draw(const fig_xf_t *f, float a) { if (Cr) fig_list_draw(&Cr->L, f, a); }
static void c_moving(const fig_xf_t *f, float a) { if (waiting()) fig_loading(f, a, FIG_REF_C, WAIT_Y, FIG_LOADING_M, false); }
static bool c_box(int b[4]) { return waiting() && fig_loading_box(FIG_REF_C, WAIT_Y, FIG_LOADING_M, b); }
static void c_press(float x, float y, bool d) { if (Cr) fig_list_press(&Cr->L, x, y, d); }
static bool c_drag(int p, int axis, float dx, float dy, float v) { (void)dx; (void)v; return Cr && fig_list_drag(&Cr->L, p, axis, dy); }
static void c_tap(float x, float y)
{
    const int k = hub_rows_hit(Cr, x, y);
    const wx_found_t *o = wx_found();
    if (k == HUB_FOOTER) { fig_sfx(FIG_SFX_CLICK); type_city(); return; }
    if (!o || k < T_FOUND || k - T_FOUND >= o->n || cVer != wx_version()) return;       // (it changed since it was drawn)
    fig_sfx(FIG_SFX_CLICK);
    wx_city_set(&o->at[k - T_FOUND].p);
    fig_nav_back();
}
static const fig_screen_t CITIES = { .name = "cities", .app = &HUB_APP, .time = true, .enter = c_enter, .step = c_step, .draw = c_draw, .draw_moving = c_moving, .moving_box = c_box,
                                     .press = c_press, .tap = c_tap, .drag = c_drag };

void hub_weather_frame(void)
{
    hub_rows_sweep(&R, &FIG_SCREEN_WEATHER);
    hub_rows_sweep(&Cr, &CITIES);
    if (!R && !Cr && wx_found()) wx_find_end();              // (the page has left)
}
