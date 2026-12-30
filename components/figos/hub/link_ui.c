// HOM32.link's page (link.h): how to link the home to a panel on the web, or to which one it is linked, when something last
// went there, whether the devices can be switched from there, and Unlink. The code is typed on the keyboard. A row of Settings opens it.
#include "hub.h"

#include <stdio.h>
#include <time.h>

#include "../sys/fig_clock.h"
#include "../sys/keyboard.h"
#include "link.h"

#define WAIT_Y 290.0f                    // what turns while the panel is asked, under its words
enum { T_UNLINK = 1, T_CONTROL };
static hub_rows_t *R;
static uint32_t ver, lang;
static int was;                          // link_state() when it was last laid out

static void build(bool keep)
{
    char b[120];
    if (!hub_rows_grow(&R, 7)) return;
    ver = link_version(); lang = fig_lang_version(); was = link_state();
    hub_rows_begin(R, LINK_NAME);
    if (was == LINK_ASKING) hub_row(R, HUB_NOTE, -1, -1, NULL, TR("Linking the hub"));
    else if (was == LINK_NONE) {
        if (link_why()) R->r[hub_row(R, HUB_CARD, -1, -1, link_why(), link_refused() ? TR("Take a new code from the web and type it.") : TR("Type the code again in a moment."))].b.sub_role = 2;
        hub_row(R, HUB_NOTE, -1, -1, NULL, TR("The devices and what they measured, on the web too. Sign in at this address: it gives you a code."));
        hub_row(R, HUB_CARD, -1, -1, LINK_SITE, NULL);
        fig_list_footer(&R->L, FIG_ICON_DEVICES, TR("Link"), false);
    } else {
        const time_t t = (time_t)link_sent();
        if (t) {
            struct tm tm;
            char hm[12];
            localtime_r(&t, &tm);
            fig__clock_hm(&tm, hm, sizeof hm, true);
            snprintf(b, sizeof b, TR("Last sent at %s"), hm);
        } else snprintf(b, sizeof b, "%s", TR("Nothing sent since it started"));
        char l[40];
        snprintf(l, sizeof l, TR("Linked to %s"), link_panel());
        hub_row(R, HUB_CARD, -1, -1, l, b);
        if (link_why()) R->r[hub_row(R, HUB_CARD, -1, -1, link_why(), TR("It is asked again by itself."))].b.sub_role = 2;
        const int c = link_control();
        R->r[hub_row(R, HUB_BUTTON, T_CONTROL, FIG_ICON_LIGHTBULB, TR("Web control"), c == LINK_CONTROL_OFF ? TR("There, only seen") : c == LINK_CONTROL_ON ? TR("From your account") : TR("Connecting"))]
            .b.trailing = c == LINK_CONTROL_OFF ? FIG_TRAIL_SWITCH_OFF : FIG_TRAIL_SWITCH_ON;
        hub_row(R, HUB_BUTTON, T_UNLINK, FIG_ICON_LAPTOP_OFF, TR("Unlink"), NULL);
        snprintf(b, sizeof b, TR("See it at %s"), LINK_SITE);
        hub_row(R, HUB_NOTE, -1, -1, NULL, b);
    }
    hub_rows_end(R, keep);
}
static void enter(void) { build(false); }
static void step(float dt)
{
    if (!R || ver != link_version() || lang != fig_lang_version()) {
        const int from = was;
        build(from == link_state());
        if (from == LINK_ASKING && was == LINK_ON && fig_nav_showing(&FIG_SCREEN_LINK)) fig_confirm_show(true, TR("Hub linked"), &HUB_APP);
    }
    if (R) fig_list_step(&R->L, dt);
}
static void draw(const fig_xf_t *f, float a) { if (R) fig_list_draw(&R->L, f, a); }
static void moving(const fig_xf_t *f, float a) { if (was == LINK_ASKING) fig_loading(f, a, FIG_REF_C, WAIT_Y, FIG_LOADING_M, false); }
static bool box(int b[4]) { return was == LINK_ASKING && fig_loading_box(FIG_REF_C, WAIT_Y, FIG_LOADING_M, b); }
static void press(float x, float y, bool d) { if (R) fig_list_press(&R->L, x, y, d); }
static bool drag(int p, int axis, float dx, float dy, float v) { (void)dx; (void)v; return R && fig_list_drag(&R->L, p, axis, dy); }

static const char *typed(const char *code, void *ctx) { (void)ctx; return link_start(code) ? NULL : TR("Busy, try again"); }
static void unlink_yes(void *ctx) { (void)ctx; link_end(); fig_confirm_show(true, TR("Unlinked"), &HUB_APP); }
static void control_yes(void *ctx) { (void)ctx; link_control_set(true); }
static void tap(float x, float y)
{
    const int k = hub_rows_hit(R, x, y);
    if (k != HUB_FOOTER && k < 1) return;
    fig_sfx(FIG_SFX_CLICK);
    if (was != link_state()) return;                         // (it changed since it was drawn)
    if (k == HUB_FOOTER) fig_keyboard_open(&(fig_keyboard_t){ .title = LINK_NAME, .hint = TR("Code"), .action = TR("Link"), .min = LINK_ID + LINK_PASS, .max = LINK_ID + LINK_PASS,
                                                              .too_short = TR("It has 8 characters"), .code = true, .part = LINK_ID, .submit = typed });
    else if (k == T_CONTROL) {
        if (link_control() != LINK_CONTROL_OFF) link_control_set(false);
        else fig_alert_open(&(fig_alert_t){ .app = &HUB_APP, .icon = FIG_ICON_LIGHTBULB, .title = TR("Allow web control?"), .on_confirm = control_yes,
                                            .text = TR("Your Google account will be able to switch the devices. Those you share with will not.") });
    } else fig_alert_open(&(fig_alert_t){ .app = &HUB_APP, .icon = FIG_ICON_LAPTOP_OFF, .title = TR("Unlink the hub?"), .text = TR("The panel keeps what it has and gets nothing more. The devices stay here as they are."), .on_confirm = unlink_yes });
}
const fig_screen_t FIG_SCREEN_LINK = { .name = "link", .app = &HUB_APP, .time = true, .enter = enter, .step = step, .draw = draw, .draw_moving = moving, .moving_box = box,
                                       .press = press, .tap = tap, .drag = drag };

void hub_link_frame(void)
{
    const bool here = R != NULL;
    hub_rows_sweep(&R, &FIG_SCREEN_LINK);
    if (here && !R) link_page_gone();
}
