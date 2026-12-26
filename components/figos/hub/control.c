// What a device with a value opens (hub.h): a light's brightness, a blind's position (the whole glass is the slider), a light
// with a white to choose (two halves: how bright, how warm), a thermostat (what it aims for, the room's own behind it). What
// is asked goes out once, when the finger lifts: a radio's messages are slow and few. The top button turns a light off and on.
#include "hub.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "esp_heap_caps.h"

typedef struct { char id[24]; float v[2], was; int n; fig_pill_t pill[2]; fig_thermo_t thermo; uint32_t ver; } one_t;
static one_t *One;                       // the thing the page is about, while there is one
#define one (*One)
static const fig_thing_t *shown(void) { return fig_thing(one.id); }
static const fig_top_bar_t *name_bar(void)
{
    static fig_top_bar_t b;
    const fig_thing_t *t = shown();
    b = (fig_top_bar_t){ .n = 1, .slot = { { .kind = FIG_SLOT_STATUS, .icon = -1, .label = t ? t->name : TR("Gone"), .a11y = "The device" } } };
    return &b;
}
/// Gone, or out of reach, while its page shows: back to where that's said.
static void leave_if_silent(const fig_thing_t *t)
{
    if ((!t || !t->reachable) && fig_nav_top() == fig_nav_current() && !fig_nav_moving()) { fig_sfx(FIG_SFX_FAILURE); fig_nav_back(); }
}
static bool blinds(void) { const fig_thing_t *t = shown(); return t && t->kind == FIG_THING_BLINDS; }

// ----- brightness, position, white -----

static void level_format(float v, char *o, int n)
{
    const int p = (int)lroundf(v * 100);
    if (p) snprintf(o, n, "%d", p); else snprintf(o, n, "%s", blinds() ? TR("Closed") : TRC("light", "Off"));
}
static void warm_format(float v, char *o, int n) { snprintf(o, n, "%s", v < 0.34f ? TR("Cool") : v < 0.67f ? TR("White") : TR("Warm")); }
static void level_changed(float v, bool done, void *ctx)
{
    if (!done) return;
    const fig_thing_t *t = shown();
    const int what = ctx ? FIG_THING_WARMTH : blinds() ? FIG_THING_POSITION : FIG_THING_LEVEL;
    if (t && fig_thing_set(t->id, what, !ctx && v < 0.005f ? 0 : v) != FIG_OK) fig_sfx(FIG_SFX_FAILURE);
    one.ver = fig_things_version() - 1;                        // (read again: what it was when it can't)
}
static void level_read(const fig_thing_t *t)
{
    one.v[0] = t->kind == FIG_THING_BLINDS ? t->position : t->on ? t->level : 0;
    one.v[1] = t->warmth;
    one.ver = fig_things_version();
}
static void level_enter(void)
{
    const fig_thing_t *t = shown();
    if (!t) return;
    level_read(t);
    one.n = t->can & FIG_THING_WARMTH ? 2 : 1;
    for (int i = 0; i < one.n; i++) {
        one.pill[i] = (fig_pill_t){ .axis = FIG_PILL_V, .size = one.n == 1 ? FIG_PILL_DISC : i ? FIG_PILL_HALF_R : FIG_PILL_HALF_L, .value = &one.v[i],
                                    .icon = i ? FIG_ICON_SUNNY : fig_thing_icon(t), .format = i ? warm_format : level_format, .changed = level_changed,
                                    .tone = one.n == 1 ? 0 : i ? FIG_PILL_TONE_QUIET : FIG_PILL_TONE_NEUTRAL, .ctx = i ? &one : NULL };
        fig_pill_init(&one.pill[i]);
    }
}
static void level_step(float dt)
{
    const fig_thing_t *t = shown();
    bool held = false;
    leave_if_silent(t);
    for (int i = 0; i < one.n; i++) held |= one.pill[i].st.dragging;
    if (t && one.ver != fig_things_version() && !held) level_read(t);
    for (int i = 0; i < one.n; i++) fig_pill_step(&one.pill[i], dt);
}
static void still(const fig_xf_t *f, float a) { (void)f; (void)a; }
static void level_moving(const fig_xf_t *f, float a) { for (int i = 0; i < one.n; i++) fig_pill_draw(f, a, &one.pill[i]); }
static bool level_box(int b[4])
{
    bool any = false;
    for (int i = 0; i < one.n; i++) {
        int k[4];
        if (!fig_pill_moving_box(&one.pill[i], k)) continue;
        if (!any) memcpy(b, k, sizeof k);
        else { if (k[0] < b[0]) b[0] = k[0]; if (k[1] < b[1]) b[1] = k[1]; if (k[2] > b[2]) b[2] = k[2]; if (k[3] > b[3]) b[3] = k[3]; }
        any = true;
    }
    return any;
}
static void level_press(float x, float y, bool d) { for (int i = 0; i < one.n; i++) fig_pill_press(&one.pill[i], x, y, d); }
static void level_tap(float x, float y) { for (int i = 0; i < one.n; i++) if (fig_pill_tap(&one.pill[i], x, y)) return; }
static bool level_drag(int p, int axis, float dx, float dy, float v)
{
    for (int i = 0; i < one.n; i++) if (fig_pill_drag(&one.pill[i], p, axis, dx, dy, v)) return true;
    return false;
}
static bool level_top(void)
{
    const fig_thing_t *t = shown();
    if (!t || !(t->can & FIG_THING_ON)) return false;
    fig_sfx(fig_thing_set(t->id, FIG_THING_ON, !t->on) == FIG_OK ? FIG_SFX_CLICK : FIG_SFX_FAILURE);
    return true;
}
static const fig_screen_t LEVEL = { .name = "level", .app = &HUB_APP, .enter = level_enter, .step = level_step, .draw = still, .draw_moving = level_moving,
                                    .moving_box = level_box, .press = level_press, .tap = level_tap, .drag = level_drag, .top_press = level_top };       // (no name over it: at 100 the fill is under it)

// ----- a thermostat -----

static void heat_changed(float v, void *ctx)
{
    (void)ctx;
    if (fig_thing_set(one.id, FIG_THING_TARGET, v) != FIG_OK) fig_sfx(FIG_SFX_FAILURE);
    one.ver = fig_things_version();
}
static void heat_enter(void)
{
    const fig_thing_t *t = shown();
    if (!t) return;
    one.v[0] = t->has & FIG_THING_TARGET ? t->target : 20;
    one.was = t->has & FIG_THING_TEMPERATURE ? t->temperature : one.v[0];
    one.ver = fig_things_version();
    one.thermo = (fig_thermo_t){ .value = &one.v[0], .previous = &one.was, .min = 5, .max = 30, .field = FIG_FIELD_HEAT, .changed = heat_changed };
    fig_thermo_init(&one.thermo);
}
static void heat_step(float dt)
{
    const fig_thing_t *t = shown();
    leave_if_silent(t);
    if (t && one.ver != fig_things_version() && !one.thermo.st.drag) {
        if (fabsf(t->target - one.v[0]) > 0.01f) fig_thermo_set(&one.thermo, t->target, t->temperature);
        one.ver = fig_things_version();
    }
    fig_thermo_step(&one.thermo, dt);
}
static void heat_moving(const fig_xf_t *f, float a) { fig_thermo_draw(f, a, &one.thermo); }
static bool heat_box(int b[4]) { return fig_thermo_moving_box(&one.thermo, b); }
static void heat_press(float x, float y, bool d) { fig_thermo_press(&one.thermo, x, y, d); }
static void heat_tap(float x, float y) { fig_thermo_tap(&one.thermo, x, y); }
static bool heat_drag(int p, int axis, float dx, float dy, float v) { return fig_thermo_drag(&one.thermo, p, axis, dx, dy, v); }
static bool heat_claim(float x, float y) { return fig_thermo_claim(&one.thermo, x, y); }
static const fig_screen_t HEAT = { .name = "thermostat", .app = &HUB_APP, .enter = heat_enter, .step = heat_step, .draw = still, .draw_moving = heat_moving,
                                   .moving_box = heat_box, .press = heat_press, .tap = heat_tap, .drag = heat_drag, .swipe_claim = heat_claim,
                                   .top_bar = name_bar, .field = FIG_FIELD_HEAT };

bool hub_opens(const fig_thing_t *t) { return (t->can & (FIG_THING_LEVEL | FIG_THING_POSITION | FIG_THING_TARGET | FIG_THING_WARMTH)) != 0; }
void hub_control(const char *id)
{
    const fig_thing_t *t = fig_thing(id);
    if (!t || (!One && !(One = heap_caps_calloc(1, sizeof *One, MALLOC_CAP_SPIRAM)))) return;
    snprintf(one.id, sizeof one.id, "%s", id);
    fig_nav_push(t->can & FIG_THING_TARGET ? &HEAT : &LEVEL, FIG_ENTER_PUSH);
}
void hub_control_frame(void)
{
    if (!One || fig_nav_has(&LEVEL) || fig_nav_has(&HEAT) || fig_nav_moving()) return;     // (one leaving is still drawn)
    heap_caps_free(One); One = NULL;
}
