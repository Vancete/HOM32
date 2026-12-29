// What the buttons do, and Settings › Buttons, where the user says it: a row for each button's press, two presses and
// hold; a tap opens what it can do. As they come (DEFAULTS): three in a row, from the left, are the home's three places, the
// notifications, the clock and the panel; two down the right side are the clock and the devices.
//
// The settings: btn.<top|bot|side>.<press|twice|hold>, a word (WORDS) or "=" and a device's id; unset while it's the
// default. They're read when a button goes down and when a page is built, never every frame.
#include "buttons.h"

#include <stdio.h>
#include <string.h>

#include "fig_home.h"
#include "fig_hw.h"
#include "fig_os.h"
#include "../hub/hub.h"

static const uint8_t DEFAULTS[SB_COUNT][SB_GESTURES] = {
    [SB_TOP] = { DO_CLOCK, DO_NOTHING, DO_NOTHING },
    [SB_BOTTOM] = { DO_HUB, DO_OFF, DO_POWER },
    [SB_SIDE] = { DO_PANEL, DO_NOTHING, DO_NOTHING },
};
static const char *const WORDS[] = { [DO_NOTHING] = "none", [DO_HUB] = "devices", [DO_CLOCK] = "clock", [DO_QS] = "qs", [DO_OFF] = "off",
                                     [DO_POWER] = "power", [DO_NOTES] = "notes", [DO_PANEL] = "panel", [DO_LIGHTS] = "lights" };
static const struct { const char *label; int icon; } SHOWN[] = {
    [DO_NOTHING] = { TRN("Nothing"), FIG_ICON_REMOVE }, [DO_HUB] = { TRN("Devices"), FIG_ICON_HOME }, [DO_CLOCK] = { TRN("Clock"), FIG_ICON_WATCH },
    [DO_QS] = { TRN("Quick settings"), FIG_ICON_SETTINGS }, [DO_OFF] = { TRN("Screen off"), FIG_ICON_CLEAR_NIGHT },
    [DO_POWER] = { TRN("Power menu"), FIG_ICON_POWER }, [DO_NOTES] = { TRN("Notifications"), FIG_ICON_NOTIFICATIONS },
    [DO_PANEL] = { TRN("Panel"), FIG_ICON_GRID }, [DO_LIGHTS] = { TRN("All lights off"), FIG_ICON_LIGHTBULB } };
static const char *const GESTURE[SB_GESTURES] = { TRN("Press"), TRN("Press twice"), TRN("Hold") };

static void key_of(int b, int g, char out[16])
{
    static const char *const B[] = { "top", "bot", "side" }, *const G[] = { "press", "twice", "hold" };
    snprintf(out, 16, "btn.%s.%s", B[b], G[g]);
}
static button_does_t default_of(int b, int g)
{
    button_does_t d = { .what = DEFAULTS[b][g] };
    if (b == SB_TOP && g == SB_HOLD && fig_has(FIG_HW_KNOB)) d.what = DO_POWER;    // (its board has no other button in reach)
    if (b == SB_BOTTOM && g == SB_PRESS && fig_has(FIG_HW_SIDE_BUTTON)) d.what = DO_NOTES;
    return d;
}
button_does_t fig__button_does(int b, int g)
{
    button_does_t d = default_of(b, g);
    char key[16], v[25];                                             // (= and an id)
    if (!fig__buttons_page() || fig_tour_on()) return d;             // (the tour teaches them as they come)
    key_of(b, g, key);
    if (!settings_get(key, v, sizeof v)) return d;
    if (v[0] == '=') { d.what = DO_THING; snprintf(d.id, sizeof d.id, "%s", v + 1); return d; }
    for (int i = 0; i < DO_THING; i++) if (!strcmp(v, WORDS[i])) d.what = (uint8_t)i;
    return d;
}
static uint32_t ver;                                                 // bumps with a choice: the page's rows
static void choose(int b, int g, int what, const char *id)
{
    const button_does_t is = default_of(b, g);
    char key[16], v[25];                                             // (= and an id)
    key_of(b, g, key);
    if (what == DO_THING) snprintf(v, sizeof v, "=%s", id);
    settings_set(key, what == DO_THING ? v : what == is.what ? NULL : WORDS[what]);
    ver++;
}

bool fig__buttons_page(void) { return !fig_has(FIG_HW_KNOB) && fig_has(FIG_HW_TOP_BUTTON); }
static bool here(int b) { return b != SB_SIDE || fig_has(FIG_HW_SIDE_BUTTON); }
/// As they lie for a person looking at the screen: three in a row on the top edge, or two down the right side.
static const char *name_of(int b)
{
    static const char *const ROW[] = { TRN("Middle button"), TRN("Left button"), TRN("Right button") }, *const SIDE[] = { TRN("Top button"), TRN("Bottom button"), "" };
    return TR((fig_has(FIG_HW_SIDE_BUTTON) ? ROW : SIDE)[b]);
}

/// Short enough for a line that says it's on, under the check mark (the glass's corners bend a longer one).
static int letters(const char *s) { int n = 0; for (; *s; s++) n += ((unsigned char)*s & 0xC0) != 0x80; return n; }
static bool fits(const char *name, const char *on, const char *off)
{
    const int a = letters(on), b = letters(off);
    return letters(name) + (a > b ? a : b) - 2 <= 17;                // (less its %s; both or neither: a switch says the same each way)
}
void fig__button_switch(const button_does_t *d, bool quiet)
{
    char say[48];
    bool ok;
    if (d->what == DO_LIGHTS) {
        const int n = hub_lights_off(true);
        ok = n >= 0;
        snprintf(say, sizeof say, ok ? n ? TRC("done", "Lights off") : TR("No lights on") : TR("Not all went off"));
    } else {
        const fig_thing_t *t = fig_thing(d->id);
        const bool on = t && !t->on, light = t && t->kind == FIG_THING_LIGHT;
        const char *const yes = light ? TRC("light", "%s on") : TR("%s on"), *const no = light ? TRC("light", "%s off") : TR("%s off");
        if (t && fits(t->name, yes, no)) snprintf(say, sizeof say, on ? yes : no, t->name);    // (its name is good until the change)
        else snprintf(say, sizeof say, "%s", light ? on ? TRC("light", "On") : TRC("light", "Off") : on ? TR("On") : TR("Off"));
        ok = t && fig_thing_set(d->id, FIG_THING_ON, on) == FIG_OK;
        if (!ok) snprintf(say, sizeof say, t ? TR("Not answering") : TR("Device removed"));
    }
    if (!quiet || !ok) fig_sfx(ok ? FIG_SFX_CLICK : FIG_SFX_FAILURE);
    // the hub's own screens and the panel show it; an alert (water, smoke) isn't covered
    const bool cards = fig_nav_top() == fig_nav_root() && fig__home_panel() && fig__home_page() >= FIG_PAGE_PANEL;
    if (fig_alert_up() || (ok && (cards || fig_nav_top()->app == &HUB_APP))) return;
    fig_confirm_show(ok, say, &HUB_APP);
}

// ===== the pages =====

static hub_rows_t *R, *Ch;
static uint32_t seen, thingsSeen, chSeen;
static int cb, cg;                                                   // the button and the gesture being chosen
extern const fig_screen_t FIG_SCREEN_BUTTON_DOES, FIG_SCREEN_BUTTONS;

static void build(bool keep)
{
    if (!hub_rows_grow(&R, 2 + SB_COUNT * (SB_GESTURES + 1))) return;
    static const uint8_t ORDER[2][SB_COUNT] = { { SB_TOP, SB_BOTTOM, SB_SIDE }, { SB_BOTTOM, SB_TOP, SB_SIDE } };
    char b[64];
    seen = ver; thingsSeen = fig_things_version();
    hub_rows_begin(R, TR("Buttons"));
    for (int k = 0; k < SB_COUNT; k++) {
        const int n = ORDER[fig_has(FIG_HW_SIDE_BUTTON)][k];
        if (!here(n)) continue;
        hub_row(R, HUB_SUB, -1, -1, name_of(n), NULL);
        for (int g = 0; g < SB_GESTURES; g++) {
            const button_does_t d = fig__button_does(n, g);
            const fig_thing_t *t = d.what == DO_THING ? fig_thing(d.id) : NULL;
            const bool gone = d.what == DO_THING && !t;
            if (t) snprintf(b, sizeof b, TR("%s, on or off"), t->name);
            else snprintf(b, sizeof b, "%s", gone ? TR("Device removed") : TR(SHOWN[d.what].label));
            const int r = hub_row(R, HUB_BUTTON, n * SB_GESTURES + g, t ? fig_thing_icon(t) : gone ? FIG_ICON_CLOSE : SHOWN[d.what].icon, TR(GESTURE[g]), b);
            if (gone) R->r[r].b.sub_role = 2;
        }
    }
    if (fig_has(FIG_HW_POWER_OFF))
        hub_row(R, HUB_NOTE, -1, -1, NULL, fig_has(FIG_HW_SIDE_BUTTON) ? TR("Held for 10 s, the middle button always cuts the power.") : TR("Held for 10 s, the top button always cuts the power."));
    hub_rows_end(R, keep);
}
static void enter(void) { build(false); }
static void step(float dt)
{
    if (!R || seen != ver || thingsSeen != fig_things_version()) build(true);
    if (R) fig_list_step(&R->L, dt);
}
static void draw(const fig_xf_t *f, float a) { if (R) fig_list_draw(&R->L, f, a); }
static void press(float x, float y, bool down) { if (R) fig_list_press(&R->L, x, y, down); }
static bool drag(int p, int axis, float dx, float dy, float v) { (void)dx; (void)v; return R && fig_list_drag(&R->L, p, axis, dy); }
static void tap(float x, float y)
{
    const int k = hub_rows_hit(R, x, y);
    if (k < 0) return;
    cb = k / SB_GESTURES; cg = k % SB_GESTURES;
    fig_sfx(FIG_SFX_CLICK);
    fig_nav_push(&FIG_SCREEN_BUTTON_DOES, FIG_ENTER_PUSH);
}
const fig_screen_t FIG_SCREEN_BUTTONS = { .name = "buttons", .time = true, .enter = enter, .step = step, .draw = draw, .press = press, .tap = tap, .drag = drag };

// ----- what one of them does: radio rows. A device's row has its place in the list as its tag -----

#define T_THING 100
static void does_row(int tag, int icon, const char *label, const char *sub, bool on)
{
    fig_button_t *k = &Ch->r[hub_row(Ch, HUB_BUTTON, tag, icon, label, sub)].b;
    k->kind = on ? FIG_BTN_TONAL : FIG_BTN_CONTAINER;
    k->trailing = on ? FIG_TRAIL_RADIO_ON : FIG_TRAIL_RADIO_OFF;
}
static void does_build(bool keep)
{
    static const uint8_t ORDER[] = { DO_CLOCK, DO_NOTES, DO_PANEL, DO_HUB, DO_QS, DO_OFF, DO_POWER, DO_NOTHING };
    if (!hub_rows_grow(&Ch, 15 + fig_things_count())) return;
    const button_does_t now = fig__button_does(cb, cg);
    chSeen = fig_things_version();
    hub_rows_begin(Ch, name_of(cb));
    hub_row(Ch, HUB_SUB, -1, -1, TR(GESTURE[cg]), NULL);
    for (int i = 0; i < (int)sizeof ORDER; i++) {
        const int d = ORDER[i];
        if (d == DO_PANEL && !fig__home_panel() && now.what != d) continue;
        does_row(d, SHOWN[d].icon, TR(SHOWN[d].label), d == DO_CLOCK ? TR("Again: devices") : d == DO_PANEL ? TR("Devices as cards") : NULL, now.what == d);
    }
    hub_row(Ch, HUB_SUB, -1, -1, TR("On and off"), NULL);
    bool light = false, any = false;
    for (int i = 0; i < fig_things_count(); i++) light |= fig_things_at(i)->kind == FIG_THING_LIGHT;
    if (light || now.what == DO_LIGHTS) does_row(DO_LIGHTS, SHOWN[DO_LIGHTS].icon, TR(SHOWN[DO_LIGHTS].label), NULL, now.what == DO_LIGHTS);
    for (int i = 0; i < fig_things_count() && Ch->n < Ch->max - 2; i++) {
        const fig_thing_t *t = fig_things_at(i);
        if (!(t->can & FIG_THING_ON)) continue;
        any = true;
        does_row(T_THING + i, fig_thing_icon(t), t->name, t->room, now.what == DO_THING && !strcmp(now.id, t->id));
    }
    if (!any) hub_row(Ch, HUB_NOTE, -1, -1, NULL, TR("A light or a plug appears here once it has been added."));
    if (cg == SB_TWICE && now.what != DO_NOTHING) hub_row(Ch, HUB_NOTE, -1, -1, NULL, TR("One press waits a quarter of a second for the second."));
    hub_rows_end(Ch, keep);
}
static void does_enter(void) { does_build(false); }
static void does_step(float dt)
{
    if (!Ch || chSeen != fig_things_version()) does_build(true);
    if (Ch) fig_list_step(&Ch->L, dt);
}
static void does_draw(const fig_xf_t *f, float a) { if (Ch) fig_list_draw(&Ch->L, f, a); }
static void does_press(float x, float y, bool down) { if (Ch) fig_list_press(&Ch->L, x, y, down); }
static bool does_drag(int p, int axis, float dx, float dy, float v) { (void)dx; (void)v; return Ch && fig_list_drag(&Ch->L, p, axis, dy); }
static void does_tap(float x, float y)
{
    const int k = hub_rows_hit(Ch, x, y);
    if (k < 0 || chSeen != fig_things_version()) return;             // (it changed since it was drawn)
    const fig_thing_t *t = k >= T_THING ? fig_things_at(k - T_THING) : NULL;
    if (k >= T_THING && !t) return;
    fig_sfx(FIG_SFX_CLICK);
    choose(cb, cg, t ? DO_THING : k, t ? t->id : NULL);
    does_build(true);
}
const fig_screen_t FIG_SCREEN_BUTTON_DOES = { .name = "button does", .time = true, .enter = does_enter, .step = does_step, .draw = does_draw,
                                              .press = does_press, .tap = does_tap, .drag = does_drag };

void fig__buttons_sweep(void) { hub_rows_sweep(&R, &FIG_SCREEN_BUTTONS); hub_rows_sweep(&Ch, &FIG_SCREEN_BUTTON_DOES); }
