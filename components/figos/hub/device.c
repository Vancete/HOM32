// One device's page (hub.h; held in the list, or tapped when it only measures): what it says now, its name (typed), its
// room, how it's heard and what it runs on, and Remove. The room's page is a row of names: those in use, the usual ones, and
// one of the user's own.
#include "hub.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "../sys/keyboard.h"
#include "energy.h"
#include "history.h"
#include "zigbee.h"

enum { T_NAME = 1, T_ROOM, T_HISTORY, T_CONTROL, T_REMOVE, T_OTHER, T_NONE, T_FIRST };
static char id[24];
static hub_rows_t *Dv, *Rm;
static uint32_t ver, kept;
extern const fig_screen_t FIG_SCREEN_DEVICE;
static const fig_screen_t ROOM;
static const fig_thing_t *shown(void) { return fig_thing(id); }

static void add(char *out, int cap, const char *s) { const int n = (int)strlen(out); snprintf(out + n, cap - n, "%s%s", n ? ", " : "", s); }
static void build(bool keep)
{
    const fig_thing_t *t = shown();
    if (!Dv || !t) return;
    ver = fig_things_version(); kept = hist_version() + nrg_version();
    fig_thing_about_t about;
    char words[40], more[120] = "", b[60];
    fig_thing_about(id, &about);
    fig_thing_words(t, words, sizeof words);
    hub_rows_begin(Dv, t->name);
    if (t->reachable) {
        if (t->has & FIG_THING_TEMPERATURE && t->kind != FIG_THING_CLIMATE && t->kind != FIG_THING_THERMOSTAT) { snprintf(b, sizeof b, "%.1f\xC2\xB0", t->temperature); add(more, sizeof more, b); }
        if (t->has & FIG_THING_HUMIDITY && t->kind != FIG_THING_CLIMATE) { snprintf(b, sizeof b, TR("%d %% RH"), (int)lroundf(t->humidity)); add(more, sizeof more, b); }
        if (t->has & FIG_THING_POWER && !(t->kind == FIG_THING_PLUG && t->on)) { snprintf(b, sizeof b, "%d W", (int)lroundf(t->power)); add(more, sizeof more, b); }
    }
    if (t->has & FIG_THING_BATTERY) { snprintf(b, sizeof b, TR("Battery %d %%"), (int)lroundf(t->battery)); add(more, sizeof more, b); }
    if (about.signal >= 0 && t->reachable) add(more, sizeof more, about.signal > 170 ? TR("strong signal") : about.signal > 80 ? TR("good signal") : TR("weak signal"));
    if (more[0] >= 'a' && more[0] <= 'z') more[0] -= 32;
    const int c = hub_row(Dv, HUB_CARD, -1, -1, words, more);
    if (!t->reachable || (t->active && (t->kind == FIG_THING_LEAK || t->kind == FIG_THING_SMOKE))) Dv->r[c].b.sub_role = 2;
    if (t->has & FIG_THING_ENERGY) {
        float day;
        char all[24], now[24];
        nrg_words(t->energy, now, sizeof now);
        snprintf(all, sizeof all, TR("%s kWh in total"), now);
        if (nrg_today(t->id, &day)) { nrg_words(day, now, sizeof now); snprintf(b, sizeof b, TR("%s kWh today"), now); hub_row(Dv, HUB_CARD, -1, -1, b, all); }
        else hub_row(Dv, HUB_CARD, -1, -1, all, NULL);
    }
    if (hub_opens(t) && t->reachable) hub_row(Dv, HUB_BUTTON, T_CONTROL, fig_thing_icon(t), t->kind == FIG_THING_BLINDS ? TR("Position") : t->kind == FIG_THING_THERMOSTAT ? TR("Temperature") : TR("Brightness"), NULL);
    if (hub_history_line(t, b, sizeof b)) hub_row(Dv, HUB_BUTTON, T_HISTORY, FIG_ICON_BAR_CHART, TR("History"), b);
    hub_row(Dv, HUB_BUTTON, T_NAME, FIG_ICON_EDIT, TR("Name"), t->name);
    hub_row(Dv, HUB_BUTTON, T_ROOM, FIG_ICON_HOME, TR("Room"), t->room[0] ? t->room : TR("None"));
    if (t->driver && t->driver->forget) hub_row(Dv, HUB_BUTTON, T_REMOVE, FIG_ICON_CLOSE, TR("Remove"), NULL);
    if (t->kind == FIG_THING_OTHER && !about.file[0]) hub_row(Dv, HUB_NOTE, -1, -1, NULL, TR("The hub doesn\xE2\x80\x99t know what it does. A driver can say it: Settings, Zigbee, Drivers."));
    if (about.maker[0] || about.model[0]) {
        snprintf(b, sizeof b, "%s%s%s", about.maker, about.maker[0] && about.model[0] ? " " : "", about.model);
        hub_row(Dv, HUB_NOTE, -1, -1, NULL, b);
    }
    if (about.file[0]) { snprintf(b, sizeof b, TR("With the driver %s"), about.file); hub_row(Dv, HUB_NOTE, -1, -1, NULL, b); }
    hub_rows_end(Dv, keep);
}
static void enter(void) { if (!Dv) Dv = hub_rows_new(10); build(false); }
static void step(float dt)
{
    if (!shown()) { if (fig_nav_top() == &FIG_SCREEN_DEVICE && !fig_nav_moving() && !fig_dialog_any()) fig_nav_back(); return; }     // (removed, or gone)
    if (!Dv) return;
    if (ver != fig_things_version() || kept != hist_version() + nrg_version()) build(true);
    fig_list_step(&Dv->L, dt);
}
static void draw(const fig_xf_t *f, float a) { if (Dv) fig_list_draw(&Dv->L, f, a); }
static void press(float x, float y, bool d) { if (Dv) fig_list_press(&Dv->L, x, y, d); }
static bool drag(int p, int axis, float dx, float dy, float v) { (void)dx; (void)v; return Dv && fig_list_drag(&Dv->L, p, axis, dy); }
static const char *name_done(const char *text, void *ctx) { (void)ctx; fig_thing_name(id, text, NULL); return NULL; }
static void remove_yes(void *ctx)
{
    (void)ctx;
    const fig_err_t e = fig_thing_forget(id);
    if (e == FIG_OK) fig_confirm_show(true, TR("Removed"), &HUB_APP);
    else fig_confirm_show(false, TR("Not removed"), &HUB_APP);
}
static void tap(float x, float y)
{
    const fig_thing_t *t = shown();
    const int k = hub_rows_hit(Dv, x, y);
    if (!t || k < 1) return;
    fig_sfx(FIG_SFX_CLICK);
    if (k == T_CONTROL) hub_control(id);
    else if (k == T_HISTORY) hub_history(id);
    else if (k == T_NAME) fig_keyboard_open(&(fig_keyboard_t){ .title = t->room[0] ? t->room : TR("Name"), .hint = TR("Name"), .action = TR("Save"), .text = t->name, .min = 1, .max = 28,
                                                                .too_short = TR("A letter or more"), .submit = name_done });
    else if (k == T_ROOM) fig_nav_push(&ROOM, FIG_ENTER_PUSH);
    else if (k == T_REMOVE) {
        char q[60];
        snprintf(q, sizeof q, TR("Remove %s?"), t->name);
        fig_alert_open(&(fig_alert_t){ .app = &HUB_APP, .icon = FIG_ICON_CLOSE, .title = q, .text = TR("It leaves the home. Pair it again to bring it back."), .on_confirm = remove_yes });
    }
}
const fig_screen_t FIG_SCREEN_DEVICE = { .name = "device", .app = &HUB_APP, .enter = enter, .step = step, .draw = draw, .press = press, .tap = tap, .drag = drag };
void hub_device(const char *which)
{
    if (!fig_thing(which)) return;
    snprintf(id, sizeof id, "%s", which);
    zb_look(id);
    fig_nav_push(&FIG_SCREEN_DEVICE, FIG_ENTER_PUSH);
}

// ----- its room -----

#define ROOMS 16
static char names[ROOMS][20];
static void rooms_add(int *n, const char *r)
{
    if (!r[0] || *n == ROOMS) return;
    for (int i = 0; i < *n; i++) if (!strcasecmp(names[i], r)) return;
    snprintf(names[(*n)++], sizeof names[0], "%s", r);
}
static void room_enter(void)
{
    const fig_thing_t *t = shown();
    int n = 0;
    if (!Rm) Rm = hub_rows_new(ROOMS + 3);
    if (!Rm || !t) return;
    for (int i = 0; i < fig_things_count(); i++) rooms_add(&n, fig_things_at(i)->room);
    for (int i = 0; fig_thing_usual_room(i); i++) rooms_add(&n, fig_thing_usual_room(i));
    hub_rows_begin(Rm, TR("Room"));
    for (int i = -1; i < n; i++) {
        const bool now = i < 0 ? !t->room[0] : !strcmp(names[i], t->room);
        const int k = hub_row(Rm, HUB_BUTTON, i < 0 ? T_NONE : T_FIRST + i, -1, i < 0 ? TR("None") : names[i], NULL);
        Rm->r[k].b.kind = now ? FIG_BTN_TONAL : FIG_BTN_CONTAINER;
        Rm->r[k].b.trailing = now ? FIG_TRAIL_RADIO_ON : FIG_TRAIL_RADIO_OFF;
    }
    hub_row(Rm, HUB_BUTTON, T_OTHER, FIG_ICON_ADD, TR("Another room"), NULL);
    hub_rows_end(Rm, false);
}
static void room_step(float dt) { if (Rm) fig_list_step(&Rm->L, dt); }
static void room_draw(const fig_xf_t *f, float a) { if (Rm) fig_list_draw(&Rm->L, f, a); }
static void room_press(float x, float y, bool d) { if (Rm) fig_list_press(&Rm->L, x, y, d); }
static bool room_drag(int p, int axis, float dx, float dy, float v) { (void)dx; (void)v; return Rm && fig_list_drag(&Rm->L, p, axis, dy); }
static const char *room_done(const char *text, void *ctx) { (void)ctx; fig_thing_name(id, NULL, text); room_enter(); return NULL; }
static void room_tap(float x, float y)
{
    const int k = hub_rows_hit(Rm, x, y);
    if (k < 1) return;
    fig_sfx(FIG_SFX_CLICK);
    if (k == T_OTHER) { fig_keyboard_open(&(fig_keyboard_t){ .title = TR("Room"), .hint = TR("Name"), .action = TR("Save"), .min = 1, .max = 18, .too_short = TR("A letter or more"), .submit = room_done }); return; }
    fig_thing_name(id, NULL, k == T_NONE ? "" : names[k - T_FIRST]);
    fig_nav_back();
}
static const fig_screen_t ROOM = { .name = "room", .app = &HUB_APP, .enter = room_enter, .step = room_step, .draw = room_draw, .press = room_press, .tap = room_tap, .drag = room_drag };

void hub_device_frame(void) { hub_rows_sweep(&Dv, &FIG_SCREEN_DEVICE); hub_rows_sweep(&Rm, &ROOM); }
