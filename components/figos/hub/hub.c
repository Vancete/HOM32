// The devices (hub.h), over the watch face: a swipe up or the bottom button opens them. By room; a tap switches what switches
// and opens what has only a value (a blind, a thermostat: control.c); a tap on what only measures, or holding any of them,
// opens its page (device.c: a light's brightness is there). The top bar's button is the room, its blind the rooms. The list ends with Settings and, as its action,
// Add device (pair.c). The same devices as cards: panel.c. For the watch faces' slots: how many lights are on, a temperature.
//
// Water or smoke rings, whatever shows: the screen comes on, a dialog says where, and a sound repeats until it's answered.
// A battery that runs low, or a device on one that has gone quiet, is told of once, in silence, with the glass's yellow edge.
#include "hub.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "fig_notify.h"
#include "energy.h"
#include "history.h"
#include "link.h"
#include "weather.h"
#include "zigbee.h"
#include "tall.h"

extern const fig_screen_t FIG_SCREEN_SETTINGS;
#define ROOMS 12
enum { T_LIGHTS = 100, T_WEATHER, T_SETTINGS };         // (under it: a row's place in fig_things_at)

static char room[20];                        // the one shown; "": all
static hub_rows_t *M;
static uint32_t listVer;
#define LIST_VER (fig_things_version() + wx_version())

static bool lit(const fig_thing_t *t) { return t->kind == FIG_THING_LIGHT && t->reachable && t->on; }
static bool here(const fig_thing_t *t) { return !room[0] || !strcmp(room, t->room); }
static int lights_on(bool all)
{
    int n = 0;
    for (int i = 0; i < fig_things_count(); i++) n += lit(fig_things_at(i)) && (all || here(fig_things_at(i)));
    return n;
}
int hub_lights_off(bool all)
{
    // (a change may move the list's order: the ids first)
    int n = 0, done = 0;
    char (*ids)[24] = heap_caps_malloc(FIG_THINGS_MAX * 24, MALLOC_CAP_SPIRAM);
    if (!ids) return -1;
    for (int i = 0; i < fig_things_count(); i++) { const fig_thing_t *t = fig_things_at(i); if (lit(t) && (all || here(t))) memcpy(ids[n++], t->id, 24); }
    for (int i = 0; i < n; i++) done += fig_thing_set(ids[i], FIG_THING_ON, 0) == FIG_OK;
    heap_caps_free(ids);
    return done == n ? n : -1;
}
/// The rooms there are, in the list's order.
static int rooms(const char *out[ROOMS])
{
    int n = 0;
    for (int i = 0; i < fig_things_count() && n < ROOMS; i++) {
        const char *r = fig_things_at(i)->room;
        if (r[0] && (!n || strcmp(out[n - 1], r))) out[n++] = r;
    }
    return n;
}

// ===== the list =====

static void build(bool keep)
{
    const char *r[ROOMS];
    const int nr = rooms(r), most = fig_things_count() + ROOMS + 6;
    if (room[0]) { bool there = false; for (int i = 0; i < nr; i++) there |= !strcmp(r[i], room); if (!there) room[0] = 0; }      // (its last device moved out)
    if (!hub_rows_grow(&M, most)) return;                    // (as big as the home)
    listVer = LIST_VER;
    const int things = fig_things_count(), on = lights_on(false);
    char words[40], b[32];
    hub_rows_begin(M, room[0] ? room : TR(HUB_APP.name));
    if (on > 1) { snprintf(b, sizeof b, TR("%d are on"), on); hub_row(M, HUB_BUTTON, T_LIGHTS, FIG_ICON_POWER, TR("Lights off"), b); }
    const char *last = "";
    for (int i = 0; i < things && M->n < M->max - 4; i++) {
        const fig_thing_t *t = fig_things_at(i);
        if (!here(t)) continue;
        if (!room[0] && strcmp(last, t->room)) hub_row(M, HUB_SUB, -1, -1, t->room[0] ? t->room : TR("No room"), NULL);
        else if (!room[0] && nr && !i && !t->room[0]) hub_row(M, HUB_SUB, -1, -1, TR("No room"), NULL);
        last = t->room;
        fig_thing_words(t, words, sizeof words);
        fig_button_t *k = &M->r[hub_row(M, HUB_BUTTON, i, fig_thing_icon(t), t->name, words)].b;
        const bool acts = t->kind <= FIG_THING_LIGHT;
        if (acts && t->on && t->reachable) k->kind = FIG_BTN_TONAL;
        if (acts && t->can & FIG_THING_ON && t->reachable) k->trailing = t->on ? FIG_TRAIL_SWITCH_ON : FIG_TRAIL_SWITCH_OFF;
        if (!t->reachable || (t->active && (t->kind == FIG_THING_LEAK || t->kind == FIG_THING_SMOKE))) k->sub_role = 2;
        else if (t->active && t->kind == FIG_THING_DOOR) k->sub_role = 1;
    }
    const bool can = fig_things_can_join();
    if (!things) hub_row(M, HUB_NOTE, -1, -1, NULL, can ? TR("No devices yet") : TR("This board has no radio for devices."));
    if (!room[0] && wx_city(NULL)) {
        wx_line(words, sizeof words);
        hub_row(M, HUB_BUTTON, T_WEATHER, wx_fresh() ? wx_icon(wx_now()->code, wx_now()->light) : FIG_ICON_PARTLY_CLOUDY_DAY, TR("Weather"), words);
    }
    if (!room[0]) hub_row(M, HUB_BUTTON, T_SETTINGS, FIG_ICON_SETTINGS, TR("Settings"), NULL);
    if (things) hub_row(M, HUB_NOTE, -1, -1, NULL, TR("Hold a device for its page: brightness, name, room."));
    if (can) fig_list_footer(&M->L, FIG_ICON_ADD, TR("Add device"), false);
    hub_rows_end(M, keep);
}

void hub_tap(const fig_thing_t *t)
{
    if (!t->can || !t->reachable) { fig_sfx(FIG_SFX_CLICK); hub_device(t->id); return; }
    if (!(t->can & FIG_THING_ON)) { fig_sfx(FIG_SFX_CLICK); hub_control(t->id); return; }
    fig_sfx(fig_thing_set(t->id, FIG_THING_ON, !t->on) == FIG_OK ? FIG_SFX_CLICK : FIG_SFX_FAILURE);
}

static struct { int row; double at; } hold;                    // a finger on a device: its row, since when
static void enter(void) { build(false); }
static void step(float dt)
{
    if (!M || listVer != LIST_VER) build(true);
    if (!M) return;
    if (hold.row >= 0 && fig_nav_top() == &FIG_SCREEN_HUB && fig_now() - hold.at >= 0.5) {
        const fig_thing_t *t = fig_things_at(hold.row);
        hold.row = -1;
        if (t) { fig_sfx(FIG_SFX_CLICK); hub_device(t->id); }
    }
    fig_list_step(&M->L, dt);
}
static void draw(const fig_xf_t *f, float a) { if (M) fig_list_draw(&M->L, f, a); }
static void press(float x, float y, bool down)
{
    if (!M) return;
    fig_list_press(&M->L, x, y, down);
    const int k = down ? hub_rows_hit(M, x, y) : -1;
    hold.row = k >= 0 && k < T_LIGHTS ? k : -1;
    hold.at = fig_now();
}
static bool drag(int p, int axis, float dx, float dy, float v) { (void)dx; (void)v; hold.row = -1; return M && fig_list_drag(&M->L, p, axis, dy); }
static void tap(float x, float y)
{
    const int k = hub_rows_hit(M, x, y);
    hold.row = -1;
    if (k == -1 || listVer != LIST_VER) return;    // (it changed since it was drawn: that row may be another's)
    if (k == HUB_FOOTER) { fig_sfx(FIG_SFX_CLICK); fig_nav_push(&FIG_SCREEN_PAIR, FIG_ENTER_PUSH); return; }
    if (k == T_SETTINGS) { fig_sfx(FIG_SFX_CLICK); fig_nav_push(&FIG_SCREEN_SETTINGS, FIG_ENTER_PUSH); return; }
    if (k == T_WEATHER) { fig_sfx(FIG_SFX_CLICK); fig_nav_push(&FIG_SCREEN_WEATHER, FIG_ENTER_PUSH); return; }
    if (k == T_LIGHTS) { fig_sfx(hub_lights_off(false) > 0 ? FIG_SFX_CLICK : FIG_SFX_FAILURE); return; }
    const fig_thing_t *t = fig_things_at(k);
    if (t) hub_tap(t);
}

// ----- the top bar: the room; its blind: the rooms -----

static int room_count(void) { const char *r[ROOMS]; return 1 + rooms(r); }
static void room_item(int i, fig_menu_item_t *o)
{
    const char *r[ROOMS];
    const int n = rooms(r);
    o->icon = i ? -1 : FIG_ICON_HOME;
    o->label = i == 0 ? TR("All rooms") : i <= n ? r[i - 1] : "";
    o->checked = i == 0 ? !room[0] : i <= n && !strcmp(room, r[i - 1]);
}
static void room_pick(int i)
{
    const char *r[ROOMS];
    const int n = rooms(r);
    snprintf(room, sizeof room, "%s", i > 0 && i <= n ? r[i - 1] : "");
    build(false);
}
static const fig_menu_t ROOMS_M = { .app = &HUB_APP, .title = TRN("Rooms"), .count = room_count, .item = room_item, .pick = room_pick };
static const fig_top_bar_t *bar(void)
{
    static fig_top_bar_t b;
    const char *r[ROOMS];
    if (!rooms(r)) return NULL;                                // (nothing to choose: TimeText alone)
    b = (fig_top_bar_t){ .n = 2, .slot = { { .kind = FIG_SLOT_BLIND, .icon = FIG_ICON_HOME, .label = room[0] ? room : TR(HUB_APP.name), .menu = &ROOMS_M }, { .kind = FIG_SLOT_TIME } } };
    return &b;
}
const fig_screen_t FIG_SCREEN_HUB = { .name = "home", .app = &HUB_APP, .time = true, .enter = enter, .step = step, .draw = draw, .press = press,
                                      .tap = tap, .drag = drag, .top_bar = bar };

// ===== the watch face's values =====

static bool on_get(fig_comp_type_t type, fig_comp_data_t *d)
{
    (void)type;
    int lights = 0;
    for (int i = 0; i < fig_things_count(); i++) lights += fig_things_at(i)->kind == FIG_THING_LIGHT;
    if (!lights) { d->type = FIG_COMP_EMPTY; return true; }
    const int n = lights_on(true);
    d->icon = FIG_ICON_LIGHTBULB;
    snprintf(d->text, sizeof d->text, "%d", n);
    snprintf(d->desc, sizeof d->desc, n == 1 ? TR("1 light on") : TR("%d lights on"), n);
    return true;
}
/// The first thermometer there is, by room.
static bool warm_get(fig_comp_type_t type, fig_comp_data_t *d)
{
    (void)type;
    for (int i = 0; i < fig_things_count(); i++) {
        const fig_thing_t *t = fig_things_at(i);
        if (!(t->has & FIG_THING_TEMPERATURE) || !t->reachable) continue;
        d->icon = FIG_ICON_THERMOSTAT;
        snprintf(d->text, sizeof d->text, "%.1f\xC2\xB0", t->temperature);
        snprintf(d->desc, sizeof d->desc, TR("%.20s, %.1f degrees"), t->room[0] ? t->room : t->name, t->temperature);
        return true;
    }
    d->type = FIG_COMP_EMPTY;
    return true;
}
static const fig_comp_provider_t LIGHTS_ON = { .id = "home.on", .name = TRN("Lights on"), .types = FIG_COMP_T(FIG_COMP_SHORT_TEXT), .get = on_get };
static const fig_comp_provider_t WARMTH = { .id = "home.warm", .name = TRN("Temperature"), .types = FIG_COMP_T(FIG_COMP_SHORT_TEXT), .get = warm_get };
static const fig_comp_provider_t *const COMPS[] = { &LIGHTS_ON, &WARMTH, NULL };

static void open(void) { if (fig_nav_has(&FIG_SCREEN_HUB)) fig_nav_jump(NULL); fig_nav_push(&FIG_SCREEN_HUB, FIG_ENTER_PUSH); }

// ===== water and smoke =====

#define RUNG 6
#define RING_FOR 300                         // s; the dialog and the notification stay after
static char rung[RUNG][24];                  // those that have been told of and still say so
static double ringNext, ringEnd;
static bool ringing(void) { return ringEnd > 0; }
bool fig__hub_ringing(void) { return ringing(); }
static void quiet(void *ctx) { (void)ctx; ringEnd = 0; }
static void answered(void *note) { quiet(NULL); fig__note_looked_at((uint32_t)(uintptr_t)note); }
static void note_tap(void *data) { open(); fig_nav_settle(); hub_device(data); }      // (over the list: back goes there)
static void alarm_for(const fig_thing_t *t)
{
    char text[80];
    const char *title = t->kind == FIG_THING_SMOKE ? TR("Smoke detected") : TR("Water leak");
    if (t->room[0]) snprintf(text, sizeof text, "%s, %s", t->name, t->room); else snprintf(text, sizeof text, "%s", t->name);
    ESP_LOGW("hub", "%s: %s", title, text);
    extern void fig__wake(void);
    fig__wake();
    const uint32_t note = fig__note_important(&HUB_APP, title, text, note_tap, t->id, 24, false);
    fig_alert_open(&(fig_alert_t){ .app = &HUB_APP, .icon = fig_thing_icon(t), .title = title, .text = text, .on_confirm = answered, .on_dismiss = answered, .on_swiped = quiet, .ctx = (void *)(uintptr_t)note });
    ringNext = 0;
    ringEnd = fig_now() + RING_FOR;
}
static void watch(void)
{
    for (int k = 0; k < RUNG; k++) {
        if (!rung[k][0]) continue;
        const fig_thing_t *t = fig_thing(rung[k]);
        if (!t || (t->reachable && !t->active)) rung[k][0] = 0;            // (dry again: next time it's told anew)
    }
    for (int i = 0; i < fig_things_count(); i++) {
        const fig_thing_t *t = fig_things_at(i);
        int at = -1;
        if (!t->active || (t->kind != FIG_THING_LEAK && t->kind != FIG_THING_SMOKE)) continue;
        for (int k = 0; k < RUNG; k++) { if (!strcmp(rung[k], t->id)) { at = -2; break; } if (!rung[k][0] && at < 0) at = k; }
        if (at < 0) continue;
        memcpy(rung[at], t->id, 24);
        alarm_for(t);
    }
}

// ===== batteries =====

#define CELL_LOW 15                          // %: told of from here down (the web page marks it there too) …
#define CELL_WELL 20                         // … and no longer so from here up
enum { LOW, GONE };
static struct { uint32_t who, note; } told[16];    // what has been told and is still so: the thing and which of the two; its notification
static uint32_t who_is(const char *id, int what)
{
    uint32_t h = 2166136261u;
    for (; *id; id++) h = (h ^ (uint8_t)*id) * 16777619u;
    return (h | 3) - (what == LOW ? 0 : 1);        // (never 0)
}
static void tell(const fig_thing_t *t, int what, bool so, bool over)
{
    const uint32_t who = who_is(t->id, what);
    int at = -1;
    for (int k = 0; k < 16; k++) { if (told[k].who == who) { at = k; so = false; break; } if (!told[k].who && at < 0) at = k; }
    if (at < 0) return;
    if (told[at].who == who) { if (over) { fig__note_over(told[at].note); told[at].who = 0; } return; }
    if (!so) return;
    char name[56], text[120];
    if (t->room[0]) snprintf(name, sizeof name, "%s, %s", t->name, t->room); else snprintf(name, sizeof name, "%s", t->name);
    if (what == LOW) snprintf(text, sizeof text, "%s: %d %%", name, (int)lroundf(t->battery));
    else snprintf(text, sizeof text, TR("%s: flat battery?"), name);
    ESP_LOGW("hub", "%s: %s", what == LOW ? "low battery" : "not answering", text);
    told[at].who = who;
    told[at].note = fig__note_important(&HUB_APP, what == LOW ? TR("Low battery") : TR("Not answering"), text, note_tap, t->id, 24, true);
}
static void watch_cells(void)
{
    for (int k = 0; k < 16; k++) {                 // one that has left the home
        bool there = !told[k].who;
        for (int i = 0; i < fig_things_count() && !there; i++) there = told[k].who == who_is(fig_things_at(i)->id, LOW) || told[k].who == who_is(fig_things_at(i)->id, GONE);
        if (!there) { fig__note_over(told[k].note); told[k].who = 0; }
    }
    for (int i = 0; i < fig_things_count(); i++) {
        const fig_thing_t *t = fig_things_at(i);
        if (!(t->has & FIG_THING_BATTERY)) continue;
        tell(t, GONE, !t->reachable, t->reachable);
        tell(t, LOW, t->reachable && t->battery <= CELL_LOW, t->battery >= CELL_WELL);
    }
}

// ===== the app =====

bool fig__hub_keep_on(void) { return ringing() || (fig_nav_has(&FIG_SCREEN_PAIR) && zb_net()->open_until > 0) || (fig_nav_has(&FIG_SCREEN_LINK) && link_state() == LINK_WAITING); }

void fig__hub_frame(void)
{
    static uint32_t seen;
    const double when = fmin(fmin(zb_frame(), hist_frame()), fmin(nrg_frame(), link_frame()));
    if (when < 1e29) fig_wake_at(&HUB_APP, when);              // (with the screen off too)
    wx_frame();
    if (seen != fig_things_version()) {
        seen = fig_things_version();
        fig_comp_changed("home.on"); fig_comp_changed("home.warm");
        watch(); watch_cells();
    }
    if (ringing()) {
        const double t = fig_now();
        if (t >= ringEnd) ringEnd = 0;
        else if (t >= ringNext) { fig_sfx_gain(FIG_SFX_ALARM, 2.0f); ringNext = t + 3; }
    }
    hub_pair_frame(); hub_control_frame(); hub_device_frame(); hub_drivers_frame(); hub_history_frame(); hub_weather_frame(); hub_link_frame(); fig__tall_frame();
    hub_rows_sweep(&M, &FIG_SCREEN_HUB);
}
static void on_frame(float dt) { (void)dt; }                   // (its time comes with fig_wake_at; the work is fig__hub_frame's)
static void on_start(void) { hold.row = -1; zb_init(); hist_init(); wx_init(); link_init(); }

extern const fig_app_icon_t HUB_ICON;          // hub_icon.c (tools/gen-app-icons.py, design/round-shell/icons/home.svg)
const fig_app_t HUB_APP = { .icon_image = &HUB_ICON,
    .id = "home", .name = TRN("Home"), .icon = FIG_ICON_HOME, .seed_now = fig_system_seed,
    .on_start = on_start, .on_frame = on_frame, .on_open = open, .complications = COMPS,
};
