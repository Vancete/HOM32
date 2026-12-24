// Home: the home's lights, plugs, blinds, thermostats and sensors in one list (fig_things.h), whatever protocol brings
// them, and the 802.15.4 radio that Zigbee and Thread use (fig_radio.h). No protocol stack is in this firmware yet: until
// one reports things, the list says so, and "Sample devices" fills it with made-up ones to try it with.
//   main      the things by room; a tap switches a light or a plug that has only that, and opens what has a value; the top
//             bar: the room as the blind button (its blind: the rooms, then Settings: the sample devices)
//   level     a light's brightness or a blind's position: the whole glass is the slider (0: off, closed); the top button
//             turns a light off and on
//   warmer    a thermostat: the temperature it aims for, the room's own behind it
//   radio     the sixteen channels as bars, the networks in reach, and the channel to use
//   face      home.on (how many lights are on), a tile (the same, with "All off")
// The side button opens it, also with the screen off (sys/os.c).
#include "home.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"

#define ROWS 46                              // the things (40), their rooms' names and the last rows, up to a list's 48
#define ROOMS 10

static char room[20];                        // the one shown; "": all
static uint32_t faceVer;

static int lights_on(void)
{
    int n = 0;
    for (int i = 0; i < fig_things_count(); i++) { const fig_thing_t *t = fig_things_at(i); n += t->kind == FIG_THING_LIGHT && t->reachable && t->on; }
    return n;
}
static void all_off(void)
{
    for (int k = 0; k < fig_things_count();) {              // (a change may move the list's order: from the start again after each)
        const fig_thing_t *t = fig_things_at(k);
        if (t->kind == FIG_THING_LIGHT && t->reachable && t->on && fig_thing_set(t->id, FIG_THING_ON, 0) == FIG_OK) k = 0; else k++;
    }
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

// ===== the sample devices: a driver of made-up things, clearly named so =====

static bool sample;
static fig_thing_t *made;                    // while they're on
static const fig_things_driver_t SAMPLE;
static const fig_thing_t MADE[] = {
    { .id = "sample:1", .name = "Ceiling light", .room = "Living room", .kind = FIG_THING_LIGHT, .has = FIG_THING_ON | FIG_THING_LEVEL, .can = FIG_THING_ON | FIG_THING_LEVEL, .on = true, .level = 0.6f },
    { .id = "sample:2", .name = "Reading lamp", .room = "Living room", .kind = FIG_THING_LIGHT, .has = FIG_THING_ON, .can = FIG_THING_ON },
    { .id = "sample:3", .name = "Blinds", .room = "Living room", .kind = FIG_THING_BLINDS, .has = FIG_THING_POSITION, .can = FIG_THING_POSITION, .position = 0.4f },
    { .id = "sample:4", .name = "Heating", .room = "Living room", .kind = FIG_THING_THERMOSTAT, .has = FIG_THING_TARGET | FIG_THING_TEMPERATURE, .can = FIG_THING_TARGET, .target = 21, .temperature = 19.5f },
    { .id = "sample:5", .name = "Coffee maker", .room = "Kitchen", .kind = FIG_THING_PLUG, .has = FIG_THING_ON | FIG_THING_POWER, .can = FIG_THING_ON, .on = true, .power = 840 },
    { .id = "sample:6", .name = "Under the sink", .room = "Kitchen", .kind = FIG_THING_LEAK, .has = FIG_THING_ACTIVE | FIG_THING_BATTERY, .battery = 80 },
    { .id = "sample:7", .name = "Front door", .room = "Hall", .kind = FIG_THING_DOOR, .has = FIG_THING_ACTIVE | FIG_THING_BATTERY, .active = true, .battery = 64 },
    { .id = "sample:8", .name = "Air", .room = "Bedroom", .kind = FIG_THING_CLIMATE, .has = FIG_THING_TEMPERATURE | FIG_THING_HUMIDITY, .temperature = 20.4f, .humidity = 48 },
};
#define NMADE (int)(sizeof MADE / sizeof MADE[0])
static fig_err_t sample_set(const char *id, int what, float v)
{
    for (int i = 0; made && i < NMADE; i++) {
        fig_thing_t *t = &made[i];
        if (strcmp(t->id, id)) continue;
        if (what == FIG_THING_ON) { t->on = v > 0.5f; if (t->has & FIG_THING_POWER) t->power = t->on ? 840 : 0; }
        else if (what == FIG_THING_LEVEL) { t->on = v > 0; if (t->on) t->level = v; }
        else if (what == FIG_THING_POSITION) t->position = v;
        else if (what == FIG_THING_TARGET) t->target = v;
        fig_thing_report(&SAMPLE, t);
        return FIG_OK;
    }
    return FIG_ERR_NOT_FOUND;
}
static const fig_things_driver_t SAMPLE = { .id = "sample", .name = "Sample devices", .set = sample_set };
static void sample_show(bool on)
{
    if (on == (made != NULL)) return;
    if (!on) {
        for (int i = 0; i < NMADE; i++) fig_thing_gone(MADE[i].id);
        heap_caps_free(made); made = NULL;
        return;
    }
    made = heap_caps_malloc(sizeof MADE, MALLOC_CAP_SPIRAM);
    if (!made) return;
    memcpy(made, MADE, sizeof MADE);
    fig_things_driver(&SAMPLE);
    for (int i = 0; i < NMADE; i++) { made[i].reachable = true; fig_thing_report(&SAMPLE, &made[i]); }
}
static void sample_turn(bool on) { sample = on; fig_settings_set(&HOME_APP, "sample", on ? "1" : "0"); sample_show(on); }

// ===== a light's brightness, a blind's position =====

static struct { char id[24]; float v; fig_pill_t pill; fig_thermo_t thermo; float was; uint32_t ver; } one;      // the thing a page is about
static const fig_thing_t *shown(void) { return fig_thing(one.id); }
static const fig_top_bar_t *name_bar(void)
{
    static fig_top_bar_t b;
    const fig_thing_t *t = shown();
    b = (fig_top_bar_t){ .n = 1, .slot = { { .kind = FIG_SLOT_STATUS, .icon = -1, .label = t ? t->name : "Gone", .a11y = "The device" } } };
    return &b;
}
static void level_format(float v, char *o, int n)
{
    const fig_thing_t *t = shown();
    const int p = (int)lroundf(v * 100);
    if (p) snprintf(o, n, "%d", p); else snprintf(o, n, "%s", t && t->kind == FIG_THING_BLINDS ? "Closed" : "Off");
}
static void level_changed(float v, bool done, void *ctx)
{
    (void)ctx;
    if (!done) return;                                         // (once, when the finger lifts: a radio's messages are slow and few)
    const fig_thing_t *t = shown();
    if (t) fig_thing_set(t->id, t->kind == FIG_THING_BLINDS ? FIG_THING_POSITION : FIG_THING_LEVEL, v < 0.005f ? 0 : v);
    one.ver = fig_things_version();
}
static float level_now(const fig_thing_t *t) { return t->kind == FIG_THING_BLINDS ? t->position : t->on ? t->level : 0; }
static void level_enter(void)
{
    const fig_thing_t *t = shown();
    if (!t) return;
    one.v = level_now(t); one.ver = fig_things_version();
    one.pill = (fig_pill_t){ .axis = FIG_PILL_V, .size = FIG_PILL_DISC, .value = &one.v, .icon = fig_thing_icon(t), .format = level_format, .changed = level_changed };
    fig_pill_init(&one.pill);
}
static void level_step(float dt)
{
    const fig_thing_t *t = shown();
    if (t && one.ver != fig_things_version() && !one.pill.st.dragging) { one.v = level_now(t); one.ver = fig_things_version(); }
    fig_pill_step(&one.pill, dt);
}
static void still(const fig_xf_t *f, float a) { (void)f; (void)a; }
static void level_moving(const fig_xf_t *f, float a) { fig_pill_draw(f, a, &one.pill); }
static bool level_box(int b[4]) { return fig_pill_moving_box(&one.pill, b); }
static void level_press(float x, float y, bool d) { fig_pill_press(&one.pill, x, y, d); }
static void level_tap(float x, float y) { fig_pill_tap(&one.pill, x, y); }
static bool level_drag(int p, int axis, float dx, float dy, float v) { return fig_pill_drag(&one.pill, p, axis, dx, dy, v); }
/// The top button: a light off, and on again as bright as it was.
static bool level_top(void)
{
    const fig_thing_t *t = shown();
    if (!t || !(t->can & FIG_THING_ON)) return false;
    fig_sfx(FIG_SFX_CLICK);
    fig_thing_set(t->id, FIG_THING_ON, !t->on);
    return true;
}
static const fig_screen_t LEVEL = { .name = "home level", .app = &HOME_APP, .enter = level_enter, .step = level_step, .draw = still, .draw_moving = level_moving,
                                    .moving_box = level_box, .press = level_press, .tap = level_tap, .drag = level_drag, .top_press = level_top, .top_bar = name_bar };

// ===== a thermostat =====

static void warm_changed(float v, void *ctx) { (void)ctx; fig_thing_set(one.id, FIG_THING_TARGET, v); one.ver = fig_things_version(); }
static void warm_enter(void)
{
    const fig_thing_t *t = shown();
    if (!t) return;
    one.v = t->target; one.was = t->temperature; one.ver = fig_things_version();
    one.thermo = (fig_thermo_t){ .value = &one.v, .previous = &one.was, .min = 5, .max = 30, .field = FIG_FIELD_HEAT, .changed = warm_changed };
    fig_thermo_init(&one.thermo);
}
static void warm_step(float dt)
{
    const fig_thing_t *t = shown();
    if (t && one.ver != fig_things_version() && !one.thermo.st.drag) {
        if (fabsf(t->target - one.v) > 0.01f) fig_thermo_set(&one.thermo, t->target, t->temperature);
        one.ver = fig_things_version();
    }
    fig_thermo_step(&one.thermo, dt);
}
static void warm_moving(const fig_xf_t *f, float a) { fig_thermo_draw(f, a, &one.thermo); }
static bool warm_box(int b[4]) { return fig_thermo_moving_box(&one.thermo, b); }
static void warm_press(float x, float y, bool d) { fig_thermo_press(&one.thermo, x, y, d); }
static void warm_tap(float x, float y) { fig_thermo_tap(&one.thermo, x, y); }
static bool warm_drag(int p, int axis, float dx, float dy, float v) { return fig_thermo_drag(&one.thermo, p, axis, dx, dy, v); }
static bool warm_claim(float x, float y) { return fig_thermo_claim(&one.thermo, x, y); }
static const fig_screen_t WARMER = { .name = "home thermostat", .app = &HOME_APP, .enter = warm_enter, .step = warm_step, .draw = still, .draw_moving = warm_moving,
                                     .moving_box = warm_box, .press = warm_press, .tap = warm_tap, .drag = warm_drag, .swipe_claim = warm_claim,
                                     .top_bar = name_bar, .field = FIG_FIELD_HEAT };

// ===== the radio =====

#define CHART_H 210
static fig_list_t *air;
static struct { char label[FIG_RADIO_NETS][28], sub[FIG_RADIO_NETS][56]; uint32_t ver; } *airText;
static const char *strength(int rssi) { return rssi > -55 ? "strong" : rssi > -75 ? "good" : rssi > -87 ? "weak" : "very weak"; }
static void chart(const fig_xf_t *f, float a, float w)
{
    const fig_theme_t *th = fig_theme();
    const fig_radio_scan_t *s = fig_radio_last();
    const int best = s->running ? 0 : fig_radio_best();
    const float base = 160, pitch = 23, x0 = w / 2 - pitch * FIG_RADIO_CHANNELS / 2;
    for (int i = 0; i < FIG_RADIO_CHANNELS; i++) {
        const int ch = FIG_RADIO_FIRST + i, dbm = s->level[i];
        float h = dbm == FIG_RADIO_QUIET ? 0 : (dbm + 100) / 70.0f;
        h = 14 + 126 * (h < 0 ? 0 : h > 1 ? 1 : h);
        int here = 0;
        for (int k = 0; k < s->n; k++) here += s->net[k].channel == ch;
        const bool known = dbm != FIG_RADIO_QUIET;
        fig_rrect(f, x0 + i * pitch + 4, base - h, pitch - 8, h, FIG_RADIUS_FULL(pitch - 8), !known ? th->surfaceContainer : ch == best ? th->primary : th->outline, a);
        if (here) fig_circle(f, x0 + i * pitch + pitch / 2, base - h - 14, 6, th->tertiary, a);
        if (ch == 11 || ch == 15 || ch == 20 || ch == 25) {
            char b[4];
            snprintf(b, sizeof b, "%d", ch);
            fig_text_c(&FIG_TYPE_LABEL_SMALL, b, f, x0 + i * pitch + pitch / 2, base + 12, th->onSurfaceVariant, a);
        }
    }
}
static void air_item(fig_list_t *L, int i, const fig_xf_t *f, float a, float w, float h, float r, bool pressed)
{
    const fig_theme_t *th = fig_theme();
    const fig_radio_scan_t *s = fig_radio_last();
    if (i == 0) { fig_list_header(f, a, "Radio", w / 2, 32); return; }
    if (i == 1) { chart(f, a, w); return; }
    if (i == 2) {
        char t[96];
        if (s->error) snprintf(t, sizeof t, "The radio didn\xE2\x80\x99t answer. Scan again.");
        else if (s->running) snprintf(t, sizeof t, "Listening on channel %d", FIG_RADIO_FIRST + (s->done < FIG_RADIO_CHANNELS ? s->done : FIG_RADIO_CHANNELS - 1));
        else if (!s->at) snprintf(t, sizeof t, "Not scanned yet");
        else snprintf(t, sizeof t, "Channel %d is the best for a new network. %s", fig_radio_best(), s->n ? "A dot marks one in use." : "No network heard.");
        fig_layer(fig_text_layer(&FIG_TYPE_BODY_SMALL, t, w - 16, 3, FIG_TEXT_CENTER), f, 8, 4, th->onSurfaceVariant, a);
        return;
    }
    if (i - 3 >= s->n || !airText) return;
    fig_button_t b = { .icon = FIG_ICON_HUB, .label = airText->label[i - 3], .sub = airText->sub[i - 3], .kind = FIG_BTN_CONTAINER };
    fig_button_draw(f, a, &b, 0, 0, w, h, r, 1, pressed);
}
static void air_build(bool keep)
{
    const fig_radio_scan_t *s = fig_radio_last();
    if (!air || !airText) return;
    airText->ver = fig_radio_version();
    const int was = air->n;
    air->n = 3 + s->n; air->draw = air_item;
    air->h[0] = FIG_LIST_HEADER_H; air->w[0] = FIG_LIST_HEADER_W; air->r0[0] = 0;
    air->h[1] = CHART_H; air->w[1] = FIG_ROW_W; air->r0[1] = 0;
    air->h[2] = 92; air->w[2] = 340; air->r0[2] = 0;
    for (int i = 0; i < s->n; i++) {
        const fig_radio_net_t *t = &s->net[i];
        snprintf(airText->label[i], sizeof airText->label[i], "%s", t->name[0] ? t->name : fig_radio_kind_name(t->kind));
        snprintf(airText->sub[i], sizeof airText->sub[i], "Channel %d, %s%s", t->channel, strength(t->rssi), t->joinable ? ", open to join" : "");
        const fig_button_t b = { .icon = FIG_ICON_HUB, .label = airText->label[i], .sub = airText->sub[i] };
        air->h[3 + i] = (int16_t)fig_button_height(&b, FIG_ROW_W); air->w[3 + i] = FIG_ROW_W; air->r0[3 + i] = FIG_RADIUS_L;
    }
    fig_list_footer(air, -1, s->running ? "Scanning" : "Scan", s->running);
    if (!keep || was != air->n) fig_list_reset(air, FIG_LIST_PAD_TOP, FIG_LIST_PAD_BOTTOM, false);
}
static void air_enter(void)
{
    if (!air) air = fig_list_alloc();
    if (!airText) airText = heap_caps_calloc(1, sizeof *airText, MALLOC_CAP_SPIRAM);
    if (!fig_radio_last()->at) fig_radio_scan();
    air_build(false);
}
static void air_step(float dt) { if (!air || !airText) return; if (airText->ver != fig_radio_version()) air_build(true); fig_list_step(air, dt); }
static void air_draw(const fig_xf_t *f, float a) { if (air) fig_list_draw(air, f, a); }
static void air_press(float x, float y, bool d) { if (air) fig_list_press(air, x, y, d); }
static void air_tap(float x, float y)
{
    if (!air || fig_list_hit(air, x, y) != FIG_LIST_FOOTER || fig_radio_last()->running) return;
    fig_sfx(FIG_SFX_CLICK);
    const fig_err_t e = fig_radio_scan();
    if (e) ESP_LOGW("home", "scan: %s", fig_err_str(e));
    air_build(false);
}
static bool air_drag(int p, int axis, float dx, float dy, float v) { return air ? fig_list_drag(air, p, axis, dy) : false; }
static const fig_screen_t RADIO = { .name = "home radio", .app = &HOME_APP, .enter = air_enter, .step = air_step, .draw = air_draw, .press = air_press,
                                    .tap = air_tap, .drag = air_drag };

// ===== the list =====

enum { IS_HEAD, IS_ROOM, IS_THING, IS_NOTE, IS_SAMPLE, IS_RADIO };
typedef struct { fig_list_t L; uint8_t kind[ROWS]; char id[ROWS][24], label[ROWS][32], sub[ROWS][40]; fig_button_t b[ROWS]; uint32_t ver; } main_t;
static main_t *M;

static void main_item(fig_list_t *L, int i, const fig_xf_t *f, float a, float w, float h, float r, bool pressed)
{
    (void)L;
    if (M->kind[i] == IS_HEAD) fig_list_header(f, a, M->label[i], w / 2, 32);
    else if (M->kind[i] == IS_ROOM) fig_list_subheader(f, a, M->label[i], 28, 32);
    else if (M->kind[i] == IS_NOTE)
        fig_layer(fig_text_layer(&FIG_TYPE_BODY_MEDIUM, "No devices yet. figOS can\xE2\x80\x99t speak Zigbee, Thread or Matter so far.", w - 16, 5, FIG_TEXT_CENTER),
                  f, 8, 4, fig_theme()->onSurfaceVariant, a);
    else fig_button_draw(f, a, &M->b[i], 0, 0, w, h, r, 1, pressed);
}
static bool opens(const fig_thing_t *t) { return (t->can & (FIG_THING_LEVEL | FIG_THING_POSITION | FIG_THING_TARGET)) != 0; }
static void row(int *n, int kind, const char *label, const char *sub, int icon)
{
    if (*n == ROWS) return;
    const int i = (*n)++;
    M->kind[i] = (uint8_t)kind; M->id[i][0] = 0;
    snprintf(M->label[i], sizeof M->label[i], "%s", label);
    snprintf(M->sub[i], sizeof M->sub[i], "%s", sub ? sub : "");
    M->b[i] = (fig_button_t){ .icon = icon, .label = M->label[i], .sub = sub ? M->sub[i] : NULL, .kind = FIG_BTN_CONTAINER };
}
static void main_build(bool keep)
{
    if (!M) return;
    M->ver = fig_things_version();
    const int was = M->L.n;
    int n = 0;
    row(&n, IS_HEAD, room[0] ? room : "Home", NULL, 0);
    const char *last = "";
    for (int i = 0; i < fig_things_count(); i++) {
        const fig_thing_t *t = fig_things_at(i);
        if (room[0] && strcmp(room, t->room)) continue;
        if (n >= ROWS - 3) break;
        if (!room[0] && strcmp(last, t->room)) row(&n, IS_ROOM, t->room[0] ? t->room : "No room", NULL, 0);
        last = t->room;
        char words[40];
        fig_thing_words(t, words, sizeof words);
        const int k = n;
        row(&n, IS_THING, t->name, words, fig_thing_icon(t));
        snprintf(M->id[k], sizeof M->id[k], "%s", t->id);
        const bool acts = t->kind <= FIG_THING_LIGHT;
        if (acts && t->on && t->reachable) M->b[k].kind = FIG_BTN_TONAL;
        if (acts && !opens(t)) M->b[k].trailing = t->on ? FIG_TRAIL_SWITCH_ON : FIG_TRAIL_SWITCH_OFF;
        if (!t->reachable) M->b[k].sub_role = 2;
        else if (t->active && t->kind == FIG_THING_LEAK) M->b[k].sub_role = 2;
        else if (t->active && t->kind == FIG_THING_DOOR) M->b[k].sub_role = 1;
    }
    if (n == 1) { row(&n, IS_NOTE, "", NULL, 0); row(&n, IS_SAMPLE, "Sample devices", "Made up, to try the app", FIG_ICON_DEVICES); }
    if (!room[0]) row(&n, IS_RADIO, "Radio", "Channels and networks near", FIG_ICON_HUB);
    M->L.n = n; M->L.draw = main_item;
    for (int i = 0; i < n; i++) {
        const int k = M->kind[i];
        M->L.w[i] = k == IS_HEAD ? FIG_LIST_HEADER_W : k == IS_NOTE ? 350 : FIG_ROW_W;
        M->L.r0[i] = k >= IS_THING && k != IS_NOTE ? FIG_RADIUS_L : 0;
        M->L.h[i] = k == IS_HEAD ? FIG_LIST_HEADER_H : k == IS_ROOM ? 80 : k == IS_NOTE ? 140 : (int16_t)fig_button_height(&M->b[i], FIG_ROW_W);
    }
    if (!keep || was != n) fig_list_reset(&M->L, FIG_LIST_PAD_TOP, FIG_LIST_PAD_BOTTOM, false);
}
static void main_enter(void)
{
    if (!M) M = heap_caps_calloc(1, sizeof *M, MALLOC_CAP_SPIRAM);
    main_build(false);
}
static void main_step(float dt) { if (!M) return; if (M->ver != fig_things_version()) main_build(true); fig_list_step(&M->L, dt); }
static void main_draw(const fig_xf_t *f, float a) { if (M) fig_list_draw(&M->L, f, a); }
static void main_press(float x, float y, bool d) { if (M) fig_list_press(&M->L, x, y, d); }
static bool main_drag(int p, int axis, float dx, float dy, float v) { return M ? fig_list_drag(&M->L, p, axis, dy) : false; }
static void main_tap(float x, float y)
{
    const int i = M ? fig_list_hit(&M->L, x, y) : -1;
    if (i < 1 || i >= M->L.n) return;
    if (M->kind[i] == IS_SAMPLE) { fig_sfx(FIG_SFX_CLICK); sample_turn(true); return; }
    if (M->kind[i] == IS_RADIO) { fig_sfx(FIG_SFX_CLICK); fig_nav_push(&RADIO, FIG_ENTER_PUSH); return; }
    const fig_thing_t *t = M->kind[i] == IS_THING ? fig_thing(M->id[i]) : NULL;
    if (!t || !t->can) return;
    fig_sfx(FIG_SFX_CLICK);
    if (!opens(t)) { if (fig_thing_set(t->id, FIG_THING_ON, !t->on) != FIG_OK) fig_sfx(FIG_SFX_FAILURE); return; }
    snprintf(one.id, sizeof one.id, "%s", t->id);
    fig_nav_push(t->can & FIG_THING_TARGET ? &WARMER : &LEVEL, FIG_ENTER_PUSH);
}

// ----- the top bar: the room; its blind: the rooms, then Settings -----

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
    main_build(false);
}
static int set_count(void) { return 1; }
static void set_item(int i, fig_menu_item_t *o) { (void)i; o->icon = FIG_ICON_DEVICES; o->label = "Sample devices"; o->sub = "Made up, to try the app"; o->kind = FIG_MENU_SWITCH; o->on = sample; }
static void set_pick(int i) { (void)i; sample_turn(!sample); if (!sample) room[0] = 0; }
static const fig_menu_t SETTINGS_M = { .app = &HOME_APP, .title = "Settings", .count = set_count, .item = set_item, .pick = set_pick };
static const fig_menu_t ROOMS_M = { .app = &HOME_APP, .title = "Rooms", .count = room_count, .item = room_item, .pick = room_pick, .settings_menu = &SETTINGS_M };
static const fig_top_bar_t *main_bar(void)
{
    static fig_top_bar_t b;
    b = (fig_top_bar_t){ .n = 1, .slot = { { .kind = FIG_SLOT_BLIND, .icon = FIG_ICON_HOME, .label = room[0] ? room : "All rooms", .menu = &ROOMS_M } } };
    return &b;
}
static const fig_screen_t MAIN = { .name = "home", .app = &HOME_APP, .enter = main_enter, .step = main_step, .draw = main_draw, .press = main_press,
                                   .tap = main_tap, .drag = main_drag, .top_bar = main_bar };

// ===== the face and the tile =====

static bool on_get(fig_comp_type_t type, fig_comp_data_t *d)
{
    (void)type;
    if (!fig_things_count()) { d->type = FIG_COMP_EMPTY; return true; }
    const int n = lights_on();
    d->icon = FIG_ICON_LIGHTBULB;
    snprintf(d->text, sizeof d->text, "%d", n);
    snprintf(d->desc, sizeof d->desc, n == 1 ? "1 light on" : "%d lights on", n);
    return true;
}
static const fig_comp_provider_t HOME_ON = { .id = "home.on", .name = "Lights on", .types = FIG_COMP_T(FIG_COMP_SHORT_TEXT), .get = on_get };
static const fig_comp_provider_t *const HOME_COMPS[] = { &HOME_ON, NULL };

static void tile_draw(const fig_xf_t *f, float a)
{
    const fig_theme_t *th = fig_theme();
    const int n = lights_on();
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
static const char *tile_button(int *icon) { *icon = -1; return lights_on() ? "All off" : fig_things_count() ? NULL : "Open"; }
static void tile_press(void) { if (lights_on()) { all_off(); fig_sfx(FIG_SFX_CLICK); } else { fig_nav_push(&MAIN, FIG_ENTER_PUSH); } }
static void tile_tap(float x, float y) { (void)x; (void)y; fig_sfx(FIG_SFX_CLICK); fig_nav_open_from(FIG_REF_C, FIG_REF_C, 120); fig_nav_push(&MAIN, FIG_ENTER_PUSH); }
static const fig_tile_t TILE = { .draw = tile_draw, .button = tile_button, .on_button = tile_press, .tap = tile_tap };

// ===== the app =====

static void on_frame(float dt)
{
    (void)dt;
    if (faceVer != fig_things_version()) { faceVer = fig_things_version(); fig_comp_changed("home.on"); }
}
static void on_open(void)
{
    if (fig_nav_has(&MAIN)) fig_nav_jump(NULL);
    fig_nav_push(&MAIN, FIG_ENTER_PUSH);
}
static void on_start(void)
{
    char v[4];
    sample = fig_settings_get(&HOME_APP, "sample", v, sizeof v) && v[0] == '1';
    sample_show(sample);
}

extern const fig_app_icon_t HOME_ICON;         // home_icon.c (tools/gen-app-icons.py, design/round-shell/icons/home.svg)
const fig_app_t HOME_APP = { .icon_image = &HOME_ICON,
    .id = "home", .name = "Home", .icon = FIG_ICON_HOME, .seed = 0xF3AE07, .needs = FIG_HW_RADIO,
    .on_start = on_start, .on_frame = on_frame, .on_open = on_open, .tile = &TILE, .complications = HOME_COMPS,
};
