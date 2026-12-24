// The devices (hub.h), over the watch face: a swipe up or the bottom button opens them. By room; a tap switches what switches
// and opens what has only a value (a blind, a thermostat: control.c); a tap on what only measures, or holding any of them,
// opens its page (device.c: a light's brightness is there). The top bar's button is the room, its blind the rooms. The list ends with Settings and, as its action,
// Add device (pair.c). On the watch face: how many lights are on, and a tile that turns them off.
//
// Water or smoke rings, whatever shows: the screen comes on, a dialog says where, and a sound repeats until it's answered.
#include "hub.h"

#include <stdio.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "zigbee.h"

extern const fig_screen_t FIG_SCREEN_SETTINGS;
#define ROOMS 12
enum { T_LIGHTS = 100, T_SETTINGS };         // (under it: a row's place in fig_things_at)

static char room[20];                        // the one shown; "": all
static hub_rows_t *M;
static uint32_t listVer;

static bool lit(const fig_thing_t *t) { return t->kind == FIG_THING_LIGHT && t->reachable && t->on; }
static bool here(const fig_thing_t *t) { return !room[0] || !strcmp(room, t->room); }
static int lights_on(bool all)
{
    int n = 0;
    for (int i = 0; i < fig_things_count(); i++) n += lit(fig_things_at(i)) && (all || here(fig_things_at(i)));
    return n;
}
static int off(bool all)
{
    // (a change may move the list's order: the ids first)
    int n = 0, done = 0;
    char (*ids)[24] = heap_caps_malloc(FIG_THINGS_MAX * 24, MALLOC_CAP_SPIRAM);
    if (!ids) return 0;
    for (int i = 0; i < fig_things_count(); i++) { const fig_thing_t *t = fig_things_at(i); if (lit(t) && (all || here(t))) memcpy(ids[n++], t->id, 24); }
    for (int i = 0; i < n; i++) done += fig_thing_set(ids[i], FIG_THING_ON, 0) == FIG_OK;
    heap_caps_free(ids);
    return done;
}
int hub_lights_off(void) { return off(true); }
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
    const int nr = rooms(r), most = fig_things_count() + ROOMS + 5;
    if (room[0]) { bool there = false; for (int i = 0; i < nr; i++) there |= !strcmp(r[i], room); if (!there) room[0] = 0; }      // (its last device moved out)
    if (!M || (M->max < most && M->max < FIG_LIST_MAX)) {      // (as big as the home; a longer one is made anew, scrolled as it was)
        hub_rows_t *N = hub_rows_new(most);
        if (N && M) { N->L = M->L; N->n = M->n; }
        if (N) { heap_caps_free(M); M = N; }
    }
    if (!M) return;
    listVer = fig_things_version();
    const int things = fig_things_count(), on = lights_on(false);
    char words[40], b[32];
    hub_rows_begin(M, room[0] ? room : "Home");
    if (on > 1) { snprintf(b, sizeof b, "%d are on", on); hub_row(M, HUB_BUTTON, T_LIGHTS, FIG_ICON_POWER, "Lights off", b); }
    const char *last = "";
    for (int i = 0; i < things && M->n < M->max - 3; i++) {
        const fig_thing_t *t = fig_things_at(i);
        if (!here(t)) continue;
        if (!room[0] && strcmp(last, t->room)) hub_row(M, HUB_SUB, -1, -1, t->room[0] ? t->room : "No room", NULL);
        else if (!room[0] && nr && !i && !t->room[0]) hub_row(M, HUB_SUB, -1, -1, "No room", NULL);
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
    if (!things) hub_row(M, HUB_NOTE, -1, -1, NULL, can ? "No devices yet" : "This board has no radio for devices.");
    if (!room[0]) hub_row(M, HUB_BUTTON, T_SETTINGS, FIG_ICON_SETTINGS, "Settings", NULL);
    if (things) hub_row(M, HUB_NOTE, -1, -1, NULL, "Hold a device for its page: brightness, name, room.");
    if (can) fig_list_footer(&M->L, FIG_ICON_ADD, "Add device", false);
    hub_rows_end(M, keep);
}

static struct { int row; double at; } hold;                    // a finger on a device: its row, since when
static void enter(void) { build(false); }
static void step(float dt)
{
    if (!M || listVer != fig_things_version()) build(true);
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
    if (k == -1 || listVer != fig_things_version()) return;    // (it changed since it was drawn: that row may be another's)
    if (k == HUB_FOOTER) { fig_sfx(FIG_SFX_CLICK); fig_nav_push(&FIG_SCREEN_PAIR, FIG_ENTER_PUSH); return; }
    if (k == T_SETTINGS) { fig_sfx(FIG_SFX_CLICK); fig_nav_push(&FIG_SCREEN_SETTINGS, FIG_ENTER_PUSH); return; }
    if (k == T_LIGHTS) { fig_sfx(off(false) ? FIG_SFX_CLICK : FIG_SFX_FAILURE); return; }
    const fig_thing_t *t = fig_things_at(k);
    if (!t) return;
    if (!t->can || !t->reachable) { fig_sfx(FIG_SFX_CLICK); hub_device(t->id); return; }
    if (!(t->can & FIG_THING_ON)) { fig_sfx(FIG_SFX_CLICK); hub_control(t->id); return; }
    fig_sfx(fig_thing_set(t->id, FIG_THING_ON, !t->on) == FIG_OK ? FIG_SFX_CLICK : FIG_SFX_FAILURE);
}

// ----- the top bar: the room; its blind: the rooms -----

static int room_count(void) { const char *r[ROOMS]; return 1 + rooms(r); }
static void room_item(int i, fig_menu_item_t *o)
{
    const char *r[ROOMS];
    const int n = rooms(r);
    o->icon = i ? -1 : FIG_ICON_HOME;
    o->label = i == 0 ? "All rooms" : i <= n ? r[i - 1] : "";
    o->checked = i == 0 ? !room[0] : i <= n && !strcmp(room, r[i - 1]);
}
static void room_pick(int i)
{
    const char *r[ROOMS];
    const int n = rooms(r);
    snprintf(room, sizeof room, "%s", i > 0 && i <= n ? r[i - 1] : "");
    build(false);
}
static const fig_menu_t ROOMS_M = { .app = &HUB_APP, .title = "Rooms", .count = room_count, .item = room_item, .pick = room_pick };
static const fig_top_bar_t *bar(void)
{
    static fig_top_bar_t b;
    const char *r[ROOMS];
    if (!rooms(r)) return NULL;                                // (nothing to choose: TimeText alone)
    b = (fig_top_bar_t){ .n = 2, .slot = { { .kind = FIG_SLOT_BLIND, .icon = FIG_ICON_HOME, .label = room[0] ? room : "Home", .menu = &ROOMS_M }, { .kind = FIG_SLOT_TIME } } };
    return &b;
}
const fig_screen_t FIG_SCREEN_HUB = { .name = "home", .app = &HUB_APP, .time = true, .enter = enter, .step = step, .draw = draw, .press = press,
                                      .tap = tap, .drag = drag, .top_bar = bar };

// ===== the watch face's values and the tile =====

static bool on_get(fig_comp_type_t type, fig_comp_data_t *d)
{
    (void)type;
    int lights = 0;
    for (int i = 0; i < fig_things_count(); i++) lights += fig_things_at(i)->kind == FIG_THING_LIGHT;
    if (!lights) { d->type = FIG_COMP_EMPTY; return true; }
    const int n = lights_on(true);
    d->icon = FIG_ICON_LIGHTBULB;
    snprintf(d->text, sizeof d->text, "%d", n);
    snprintf(d->desc, sizeof d->desc, n == 1 ? "1 light on" : "%d lights on", n);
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
        snprintf(d->desc, sizeof d->desc, "%.20s, %.1f degrees", t->room[0] ? t->room : t->name, t->temperature);
        return true;
    }
    d->type = FIG_COMP_EMPTY;
    return true;
}
static const fig_comp_provider_t LIGHTS_ON = { .id = "home.on", .name = "Lights on", .types = FIG_COMP_T(FIG_COMP_SHORT_TEXT), .get = on_get };
static const fig_comp_provider_t WARMTH = { .id = "home.warm", .name = "Temperature", .types = FIG_COMP_T(FIG_COMP_SHORT_TEXT), .get = warm_get };
static const fig_comp_provider_t *const COMPS[] = { &LIGHTS_ON, &WARMTH, NULL };

static void tile_draw(const fig_xf_t *f, float a)
{
    const fig_theme_t *th = fig_theme();
    const int n = lights_on(true);
    char b[8];
    if (!fig_things_count()) {
        fig_icon(f, FIG_ICON_HOME, FIG_REF_C, 190, FIG_ICON_SIZE_XL, th->primary, a);
        fig_text_mid(&FIG_TYPE_TITLE_SMALL, "No devices yet", f, FIG_REF_C, 262, th->onSurfaceVariant, a);
        return;
    }
    snprintf(b, sizeof b, "%d", n);
    fig_icon(f, FIG_ICON_LIGHTBULB, FIG_REF_C - 44, 196, FIG_ICON_SIZE_L, n ? th->primary : th->outline, a);
    fig_text_mid(&FIG_TYPE_NUMERAL_MEDIUM, b, f, FIG_REF_C + 26, 196, th->onSurface, a);
    fig_text_mid(&FIG_TYPE_TITLE_SMALL, n == 1 ? "light on" : "lights on", f, FIG_REF_C, 268, th->onSurfaceVariant, a);
}
static const char *tile_button(int *icon) { *icon = -1; return lights_on(true) ? "All off" : fig_things_count() ? NULL : "Open"; }
static void open(void) { if (fig_nav_has(&FIG_SCREEN_HUB)) fig_nav_jump(NULL); fig_nav_push(&FIG_SCREEN_HUB, FIG_ENTER_PUSH); }
static void tile_press(void) { if (lights_on(true)) fig_sfx(hub_lights_off() ? FIG_SFX_CLICK : FIG_SFX_FAILURE); else open(); }
static void tile_tap(float x, float y) { (void)x; (void)y; fig_sfx(FIG_SFX_CLICK); fig_nav_open_from(FIG_REF_C, FIG_REF_C, 120); open(); }
static const fig_tile_t TILE = { .draw = tile_draw, .button = tile_button, .on_button = tile_press, .tap = tile_tap };

// ===== water and smoke =====

#define RUNG 6
#define RING_FOR 300                         // s; the dialog and the notification stay after
static char rung[RUNG][24];                  // those that have been told of and still say so
static double ringNext, ringEnd;
static bool ringing(void) { return ringEnd > 0; }
static void quiet(void *ctx) { (void)ctx; ringEnd = 0; }
static void note_tap(void *data) { open(); hub_device(data); }
static void alarm_for(const fig_thing_t *t)
{
    char text[80];
    const char *title = t->kind == FIG_THING_SMOKE ? "Smoke detected" : "Water leak";
    if (t->room[0]) snprintf(text, sizeof text, "%s, %s", t->name, t->room); else snprintf(text, sizeof text, "%s", t->name);
    ESP_LOGW("hub", "%s: %s", title, text);
    extern void fig__wake(void);
    extern void fig__note_keep(const fig_app_t *, const char *, const char *, void (*)(void *), const void *, int);
    fig__wake();
    fig__note_keep(&HUB_APP, title, text, note_tap, t->id, 24);
    fig_alert_open(&(fig_alert_t){ .app = &HUB_APP, .icon = fig_thing_icon(t), .title = title, .text = text, .on_confirm = quiet, .on_dismiss = quiet, .on_swiped = quiet });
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

// ===== the app =====

bool fig__hub_keep_on(void) { return ringing() || (fig_nav_has(&FIG_SCREEN_PAIR) && zb_net()->open_until > 0); }

void fig__hub_frame(void)
{
    static uint32_t seen;
    zb_frame();
    if (seen != fig_things_version()) {
        seen = fig_things_version();
        fig_comp_changed("home.on"); fig_comp_changed("home.warm");
        watch();
    }
    if (ringing()) {
        const double t = fig_now();
        if (t >= ringEnd) ringEnd = 0;
        else if (t >= ringNext) { fig_sfx_gain(FIG_SFX_ALARM, 2.0f); ringNext = t + 3; }
    }
    hub_pair_frame(); hub_device_frame();
    hub_rows_sweep(&M, &FIG_SCREEN_HUB);
}
static void on_frame(float dt) { (void)dt; }                   // (its time comes with fig_wake_at; the work is fig__hub_frame's)
static void on_start(void) { hold.row = -1; zb_init(); }

extern const fig_app_icon_t HUB_ICON;          // hub_icon.c (tools/gen-app-icons.py, design/round-shell/icons/home.svg)
const fig_app_t HUB_APP = { .icon_image = &HUB_ICON,
    .id = "home", .name = "Home", .icon = FIG_ICON_HOME, .seed = 0xF3AE07,
    .on_start = on_start, .on_frame = on_frame, .on_open = open, .tile = &TILE, .complications = COMPS,
};
