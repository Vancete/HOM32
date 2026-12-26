// Add a device, and the Zigbee network's page (hub.h). Devices can join only while Add a device shows (three minutes at a
// time: a network left open lets the neighbours' in). The first pairing makes the network, on the channel the radio finds
// quietest; the channels' chart is that search's (while the network runs, the radio is the network's).
#include "hub.h"
#include "zigbee.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define OPEN_S 180
enum { T_ADD = 1, T_RADIO, T_DRIVERS, T_RESET, T_NEW };

// ----- Add a device -----

static hub_rows_t *Pr, *Nt, *Rd;
static uint32_t ver;
static int shownLeft = -1, readyWas;
static int left(void) { const zb_net_t *n = zb_net(); return n->open_until > 0 ? (int)ceilf((float)(n->open_until - fig_now())) : 0; }
_Static_assert(FIG_THINGS_MAX == 40, "the words below say how many");
static bool opening(void) { const zb_state_t s = zb_net()->state; return s == ZB_LISTENING || s == ZB_STARTING; }
static const char *failed(void) { return zb_net()->error == FIG_ERR_NO_MEM ? TR("Not enough memory. Restart the hub.") : TR("The radio didn\xE2\x80\x99t start."); }

static void pair_build(bool keep)
{
    if (!Pr) return;
    const zb_net_t *n = zb_net();
    const int s = left(), k = zb_new_count();
    char b[120];
    ver = zb_version() + fig_things_version(); shownLeft = s;
    hub_rows_begin(Pr, TR("Add a device"));
    if (n->state == ZB_NONE) hub_row(Pr, HUB_CARD, -1, -1, TR("No radio"), TR("This board has no Zigbee radio."));
    else if (n->state == ZB_FAILED) { const int c = hub_row(Pr, HUB_CARD, -1, -1, TR("Something went wrong"), failed()); Pr->r[c].b.sub_role = 2; }
    else if (opening()) hub_row(Pr, HUB_CARD, -1, -1, TR("Making the network"), n->state == ZB_LISTENING ? TR("Looking for the quietest channel.") : TR("Starting it. This happens once."));
    else if (fig_things_count() >= FIG_THINGS_MAX) hub_row(Pr, HUB_CARD, -1, -1, TR("The hub is full"), TR("It has 40 devices. Remove one first."));
    else if (s > 0) {
        snprintf(b, sizeof b, k ? TR("%d:%02d left") : TR("%d:%02d left. Put the device in pairing mode, close to the hub."), s / 60, s % 60);
        hub_row(Pr, HUB_CARD, -1, -1, k ? TR("Looking for more") : TR("Looking for devices"), b);
    } else hub_row(Pr, HUB_CARD, -1, -1, k ? TR("Done") : TR("Nothing found"), k ? TR("Tap a device to name it.") : TR("Reset the device as its instructions say, and look again."));
    for (int i = 0; i < k && i < Pr->max - 3; i++) {
        zb_new_t d;
        if (!zb_new_at(i, &d)) break;
        const fig_thing_t *t = d.id[0] ? fig_thing(d.id) : NULL;
        if (d.failed) snprintf(b, sizeof b, TR("It stopped answering. Try nearer."));
        else if (!d.ready) snprintf(b, sizeof b, TR("Setting up, %d %%"), d.pct);
        else snprintf(b, sizeof b, TR("Tap to name it"));
        const int r = hub_row(Pr, HUB_BUTTON, T_NEW + i, t ? fig_thing_icon(t) : FIG_ICON_HUB, t && d.ready ? t->name : d.model[0] ? d.model : TR("New device"), b);
        if (d.failed) Pr->r[r].b.sub_role = 2;
        if (d.ready) Pr->r[r].b.kind = FIG_BTN_TONAL;
    }
    if (n->state != ZB_NONE) fig_list_footer(&Pr->L, -1, s > 0 || opening() ? TR("Stop") : n->state == ZB_FAILED ? TR("Try again") : TR("Look again"), s > 0 || opening());
    hub_rows_end(Pr, keep);
}
static int ready_count(void) { int n = 0; zb_new_t d; for (int i = 0; zb_new_at(i, &d); i++) n += d.ready; return n; }
static void pair_enter(void)
{
    zb_new_clear();
    readyWas = 0;
    zb_open(OPEN_S);
    if (!Pr) Pr = hub_rows_new(12);
    pair_build(false);
}
static void pair_step(float dt)
{
    if (!Pr) return;
    if (ver != zb_version() + fig_things_version() || shownLeft != left()) {
        const int r = ready_count();
        if (r > readyWas) fig_sfx(FIG_SFX_SUCCESS);
        readyWas = r;
        pair_build(true);
    }
    fig_list_step(&Pr->L, dt);
}
static void pair_draw(const fig_xf_t *f, float a) { if (Pr) fig_list_draw(&Pr->L, f, a); }
static void pair_press(float x, float y, bool d) { if (Pr) fig_list_press(&Pr->L, x, y, d); }
static bool pair_drag(int p, int axis, float dx, float dy, float v) { (void)dx; (void)v; return Pr && fig_list_drag(&Pr->L, p, axis, dy); }
static void pair_tap(float x, float y)
{
    const int k = hub_rows_hit(Pr, x, y);
    if (k == HUB_FOOTER) {
        fig_sfx(FIG_SFX_CLICK);
        if (left() > 0 || opening()) zb_open(0); else zb_open(OPEN_S);
        pair_build(true);
        return;
    }
    zb_new_t d;
    if (k < T_NEW || !zb_new_at(k - T_NEW, &d) || !d.ready || !d.id[0]) return;
    fig_sfx(FIG_SFX_CLICK);
    hub_device(d.id);
}
const fig_screen_t FIG_SCREEN_PAIR = { .name = "add device", .app = &HUB_APP, .enter = pair_enter, .step = pair_step, .draw = pair_draw, .press = pair_press, .tap = pair_tap, .drag = pair_drag };

// ----- the radio's channels -----

#define CHART_H 210
static uint32_t airVer;
static const char *strength(int rssi) { return rssi > -55 ? TR("strong") : rssi > -75 ? TR("good") : rssi > -87 ? TR("weak") : TR("very weak"); }
static void chart(const fig_xf_t *f, float a, float w, float h, int tag)
{
    (void)h; (void)tag;
    const fig_theme_t *th = fig_theme();
    const fig_radio_scan_t *s = fig_radio_last();
    const int mine = zb_net()->state == ZB_ON ? zb_net()->channel : s->running ? 0 : fig_radio_best();
    const float base = 160, pitch = 23, x0 = w / 2 - pitch * FIG_RADIO_CHANNELS / 2;
    for (int i = 0; i < FIG_RADIO_CHANNELS; i++) {
        const int ch = FIG_RADIO_FIRST + i, dbm = s->level[i];
        float t = dbm == FIG_RADIO_QUIET ? 0 : (dbm + 100) / 70.0f;
        t = 14 + 126 * (t < 0 ? 0 : t > 1 ? 1 : t);
        int near = 0;
        for (int k = 0; k < s->n; k++) near += s->net[k].channel == ch;
        const bool known = dbm != FIG_RADIO_QUIET;
        fig_rrect(f, x0 + i * pitch + 4, base - t, pitch - 8, t, FIG_RADIUS_FULL(pitch - 8), ch == mine ? th->primary : !known ? th->surfaceContainer : th->outline, a);
        if (near) fig_circle(f, x0 + i * pitch + pitch / 2, base - t - 14, 6, th->tertiary, a);
        if (ch == 11 || ch == 15 || ch == 20 || ch == 25) {
            char b[4];
            snprintf(b, sizeof b, "%d", ch);
            fig_text_c(&FIG_TYPE_LABEL_SMALL, b, f, x0 + i * pitch + pitch / 2, base + 12, th->onSurfaceVariant, a);
        }
    }
}
static void air_build(bool keep)
{
    if (!Rd) return;
    const fig_radio_scan_t *s = fig_radio_last();
    const bool on = zb_net()->state == ZB_ON;
    char t[120], l[28];
    airVer = fig_radio_version();
    hub_rows_begin(Rd, TR("Channels"));
    const int c = hub_row(Rd, HUB_CUSTOM, -1, -1, NULL, NULL);
    Rd->r[c].h = CHART_H; Rd->r[c].draw = chart;
    if (s->error) snprintf(t, sizeof t, TR("The radio didn\xE2\x80\x99t answer. Scan again."));
    else if (s->running) snprintf(t, sizeof t, TR("Listening on channel %d"), FIG_RADIO_FIRST + (s->done < FIG_RADIO_CHANNELS ? s->done : FIG_RADIO_CHANNELS - 1));
    else if (on) snprintf(t, sizeof t, TR("This home is on channel %d. The rest is what was heard when the network was made."), zb_net()->channel);
    else if (!s->at) snprintf(t, sizeof t, TR("Not scanned yet"));
    else snprintf(t, sizeof t, TR("Channel %d is the best for the network. %s"), fig_radio_best(), s->n ? TR("A dot marks one in use.") : TR("No network heard."));
    hub_row(Rd, HUB_NOTE, -1, -1, NULL, t);
    for (int i = 0; i < s->n; i++) {
        const fig_radio_net_t *n = &s->net[i];
        snprintf(l, sizeof l, "%s", n->name[0] ? n->name : fig_radio_kind_name(n->kind));
        snprintf(t, sizeof t, TR("Channel %d, %s%s"), n->channel, strength(n->rssi), n->joinable ? TR(", open to join") : "");
        hub_row(Rd, HUB_BUTTON, -1, FIG_ICON_HUB, l, t);
    }
    if (!on) fig_list_footer(&Rd->L, -1, s->running ? TR("Scanning") : TR("Scan"), s->running);
    hub_rows_end(Rd, keep);
}
static void air_enter(void)
{
    if (!Rd) Rd = hub_rows_new(4 + FIG_RADIO_NETS);
    if (!fig_radio_last()->at && zb_net()->state != ZB_ON) fig_radio_scan();
    air_build(false);
}
static void air_step(float dt) { if (!Rd) return; if (airVer != fig_radio_version()) air_build(true); fig_list_step(&Rd->L, dt); }
static void air_draw(const fig_xf_t *f, float a) { if (Rd) fig_list_draw(&Rd->L, f, a); }
static void air_press(float x, float y, bool d) { if (Rd) fig_list_press(&Rd->L, x, y, d); }
static void air_tap(float x, float y)
{
    if (hub_rows_hit(Rd, x, y) != HUB_FOOTER || fig_radio_last()->running) return;
    fig_sfx(FIG_SFX_CLICK);
    fig_radio_scan();
    air_build(true);
}
static bool air_drag(int p, int axis, float dx, float dy, float v) { (void)dx; (void)v; return Rd && fig_list_drag(&Rd->L, p, axis, dy); }
static const fig_screen_t RADIO = { .name = "channels", .app = &HUB_APP, .enter = air_enter, .step = air_step, .draw = air_draw, .press = air_press, .tap = air_tap, .drag = air_drag };

// ----- the network -----

static uint32_t netVer;
static void net_build(bool keep)
{
    if (!Nt) return;
    const zb_net_t *n = zb_net();
    char b[60];
    netVer = zb_version() + drv_version();
    hub_rows_begin(Nt, "Zigbee");
    if (n->state == ZB_ON) {
        char k[24];
        snprintf(k, sizeof k, n->devices == 1 ? TR("1 device") : TR("%d devices"), n->devices);
        snprintf(b, sizeof b, TR("%s, channel %d, network %04X"), k, n->channel, n->pan);
        hub_row(Nt, HUB_CARD, -1, -1, TRC("network", "On"), b);
    } else if (n->state == ZB_FAILED) { const int c = hub_row(Nt, HUB_CARD, -1, -1, TR("Not running"), failed()); Nt->r[c].b.sub_role = 2; }
    else if (opening()) hub_row(Nt, HUB_CARD, -1, -1, TR("Starting"), NULL);
    else if (n->state == ZB_NONE) hub_row(Nt, HUB_CARD, -1, -1, TR("No radio"), TR("This board has no Zigbee radio."));
    else hub_row(Nt, HUB_CARD, -1, -1, TR("No network yet"), TR("Adding the first device makes it."));
    if (n->state != ZB_NONE) {
        hub_row(Nt, HUB_BUTTON, T_ADD, FIG_ICON_ADD, TR("Add a device"), NULL);
        if (n->state != ZB_ON || fig_radio_last()->at) hub_row(Nt, HUB_BUTTON, T_RADIO, FIG_ICON_BAR_CHART, TR("Channels"), NULL);
        snprintf(b, sizeof b, drv_count() ? TR("%d installed") : TR("For those that stray from the standard"), drv_count());
        hub_row(Nt, HUB_BUTTON, T_DRIVERS, FIG_ICON_DESCRIPTION, TR("Drivers"), b);
        if (n->state == ZB_ON || n->devices) hub_row(Nt, HUB_BUTTON, T_RESET, FIG_ICON_RESTART, TR("Start over"), TR("Forgets the network"));
    }
    hub_rows_end(Nt, keep);
}
static void net_enter(void) { if (!Nt) Nt = hub_rows_new(6); net_build(false); }
static void net_step(float dt) { if (!Nt) return; if (netVer != zb_version() + drv_version()) net_build(true); fig_list_step(&Nt->L, dt); }
static void net_draw(const fig_xf_t *f, float a) { if (Nt) fig_list_draw(&Nt->L, f, a); }
static void net_press(float x, float y, bool d) { if (Nt) fig_list_press(&Nt->L, x, y, d); }
static bool net_drag(int p, int axis, float dx, float dy, float v) { (void)dx; (void)v; return Nt && fig_list_drag(&Nt->L, p, axis, dy); }
static void reset_yes(void *ctx) { (void)ctx; fig_confirm_show(true, TR("Forgotten"), &HUB_APP); zb_reset(); }
static void net_tap(float x, float y)
{
    const int k = hub_rows_hit(Nt, x, y);
    if (k < 1) return;
    fig_sfx(FIG_SFX_CLICK);
    if (k == T_ADD) fig_nav_push(&FIG_SCREEN_PAIR, FIG_ENTER_PUSH);
    else if (k == T_RADIO) fig_nav_push(&RADIO, FIG_ENTER_PUSH);
    else if (k == T_DRIVERS) fig_nav_push(&FIG_SCREEN_DRIVERS, FIG_ENTER_PUSH);
    else if (k == T_RESET) fig_alert_open(&(fig_alert_t){ .app = &HUB_APP, .icon = FIG_ICON_RESTART, .title = TR("Start over?"),
                                                         .text = TR("Every device leaves and has to be paired again. The hub restarts."), .on_confirm = reset_yes });
}
const fig_screen_t FIG_SCREEN_ZIGBEE = { .name = "zigbee", .app = &HUB_APP, .time = true, .enter = net_enter, .step = net_step, .draw = net_draw, .press = net_press, .tap = net_tap, .drag = net_drag };

void hub_pair_frame(void)
{
    // the page left, or the screen off: nobody else comes in
    static bool was;
    const bool here = (fig_nav_has(&FIG_SCREEN_PAIR)) && !fig_locked();
    if (was && !here) zb_open(0);
    was = here;
    hub_rows_sweep(&Pr, &FIG_SCREEN_PAIR); hub_rows_sweep(&Nt, &FIG_SCREEN_ZIGBEE); hub_rows_sweep(&Rd, &RADIO);
}
