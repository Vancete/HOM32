// HOM32.link's page (link.h): the code to type on the web to link the home to a panel there, or to which one it is linked, when
// something last went there, whether the devices can be switched from there, and Unlink. A row of Settings opens it.
#include "hub.h"

#include <stdio.h>
#include <time.h>

#include "../sys/fig_clock.h"
#include "link.h"

#define WAIT_Y 290.0f                    // what turns while a code is asked for, under its words
#define CODE_H 132
enum { T_UNLINK = 1, T_CONTROL };
static hub_rows_t *R;
static uint32_t ver, lang;
static int was;                          // link_state() when it was last laid out

/// The code in its two parts, as the page has them.
static void code_row(const fig_xf_t *f, float a, float w, float h, int tag)
{
    (void)tag;
    static const fig_text_style_t *const ROLES[] = { &FIG_TYPE_DISPLAY_MEDIUM, &FIG_TYPE_DISPLAY_SMALL, &FIG_TYPE_TITLE_LARGE };
    const fig_theme_t *th = fig_theme();
    const char *const code = link_code();
    char one[LINK_ID + 1], all[LINK_CODE + 3];
    fig_rrect(f, 0, 0, w, h, FIG_RADIUS_M, th->surfaceContainer, a);
    if (!code[0]) return;                                    // (it is over, and the page is leaving)
    snprintf(one, sizeof one, "%s", code);
    snprintf(all, sizeof all, "%s  %s", one, code + LINK_ID);
    const fig_text_style_t *const st = fig_text_fit(ROLES, 3, all, FIG_ROW_W, h, FIG_PAD_SCREEN, FIG_PAD_SCREEN);
    const float w1 = fig_text_width(st, one), w2 = fig_text_width(st, code + LINK_ID), x = (w - w1 - FIG_SPACE_L - w2) / 2;
    fig_text_mid(st, one, f, x + w1 / 2, h / 2, th->onSurface, a);
    fig_text_mid(st, code + LINK_ID, f, x + w1 + FIG_SPACE_L + w2 / 2, h / 2, th->primary, a);
}
static void build(bool keep)
{
    char b[120];
    if (!hub_rows_grow(&R, 7)) return;
    ver = link_version(); lang = fig_lang_version(); was = link_state();
    hub_rows_begin(R, LINK_NAME);
    if (was == LINK_ASKING) hub_row(R, HUB_NOTE, -1, -1, NULL, TR("Asking for a code"));
    else if (was == LINK_WAITING) {
        hub_row_t *const r = &R->r[hub_row(R, HUB_CUSTOM, -1, -1, NULL, NULL)];
        r->draw = code_row; r->h = CODE_H;
        snprintf(b, sizeof b, TR("Sign in at %s, tap Link a hub and type this code. It lasts 15 minutes."), LINK_SITE);
        hub_row(R, HUB_NOTE, -1, -1, NULL, b);
    } else if (was == LINK_NONE) {
        if (link_why()) R->r[hub_row(R, HUB_CARD, -1, -1, link_why(), TR("Tap Link to get a code."))].b.sub_role = 2;
        snprintf(b, sizeof b, TR("The devices and what they measured, also on the web, at %s."), LINK_SITE);
        hub_row(R, HUB_NOTE, -1, -1, NULL, b);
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
        R->r[hub_row(R, HUB_BUTTON, T_CONTROL, FIG_ICON_LIGHTBULB, TR("Web control"), c == LINK_CONTROL_OFF ? TR("There, only seen") : c == LINK_CONTROL_ON ? TR("Switched there") : TR("Connecting"))]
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
        if (from == LINK_WAITING && was == LINK_ON && fig_nav_showing(&FIG_SCREEN_LINK)) fig_confirm_show(true, TR("Hub linked"), &HUB_APP);
    }
    if (R) fig_list_step(&R->L, dt);
}
static void draw(const fig_xf_t *f, float a) { if (R) fig_list_draw(&R->L, f, a); }
static void moving(const fig_xf_t *f, float a) { if (was == LINK_ASKING) fig_loading(f, a, FIG_REF_C, WAIT_Y, FIG_LOADING_M, false); }
static bool box(int b[4]) { return was == LINK_ASKING && fig_loading_box(FIG_REF_C, WAIT_Y, FIG_LOADING_M, b); }
static void press(float x, float y, bool d) { if (R) fig_list_press(&R->L, x, y, d); }
static bool drag(int p, int axis, float dx, float dy, float v) { (void)dx; (void)v; return R && fig_list_drag(&R->L, p, axis, dy); }

static void unlink_yes(void *ctx) { (void)ctx; link_end(); fig_confirm_show(true, TR("Unlinked"), &HUB_APP); }
static void control_yes(void *ctx) { (void)ctx; link_control_set(true); }
static void tap(float x, float y)
{
    const int k = hub_rows_hit(R, x, y);
    if (k != HUB_FOOTER && k < 1) return;
    fig_sfx(FIG_SFX_CLICK);
    if (was != link_state()) return;                         // (it changed since it was drawn)
    if (k == HUB_FOOTER) link_start();
    else if (k == T_CONTROL) {
        if (link_control() != LINK_CONTROL_OFF) link_control_set(false);
        else fig_alert_open(&(fig_alert_t){ .app = &HUB_APP, .icon = FIG_ICON_LIGHTBULB, .title = TR("Allow web control?"), .on_confirm = control_yes,
                                            .text = TR("Your Google account and those you share the hub with will be able to switch the devices.") });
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
