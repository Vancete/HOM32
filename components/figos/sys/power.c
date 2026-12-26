// The power menu (nav-model §2: the bottom button's hold, as it comes): an AlertDialog with its buttons in its content
// block, Restart and Turn off (in safe mode Leave safe mode over them), and Cancel as the EdgeButton at the bottom. A choice
// shows a ConfirmationDialog ("Restarting", "Turning off") for a moment, then esp_restart() or the AXP2101's power-off
// (board_power_off). Turned off, the board comes back with a press of the top (PWR) key.
#include <math.h>

#include "fig_os.h"
#include "fig_hw.h"
#include "fig_dialog.h"
#include "esp_system.h"
#include "figos.h"
#include "widgets.h"

static enum { PW_NONE, PW_RESTART, PW_OFF } pending;
static double at;
static bool open_;

// the buttons: 340 px wide stadiums, centred between y 64 and FOOT (their round ends inside the glass), above the
// EdgeButton: two or safe mode's three of 96 px (76 on a round glass, which hasn't the room)
enum { B_LEAVE, B_RESTART, B_OFF };
#define BX 63
#define BW 340
#define GAP FIG_SPACE_XS
#define FOOT (FIG_EDGE_TOP - 40)
extern bool fig_safe_mode(void);
static int first(void) { return fig_safe_mode() ? B_LEAVE : B_RESTART; }
static float btn_h(void) { return fig_safe_mode() && !FIG_GLASS_CORNER ? 76 : FIG_TARGET_MIN; }
static float btn_y(int i)
{
    const int n = B_OFF + 1 - first();
    return (64 + FOOT - n * btn_h() - (n - 1) * GAP) / 2 + (i - first()) * (btn_h() + GAP);
}
static int btn_at(float x, float y)
{
    for (int i = first(); i <= B_OFF; i++)
        if (x >= BX && x < BX + BW && y >= btn_y(i) && y < btn_y(i) + btn_h()) return i;
    return -1;
}

static void draw_content(const fig_xf_t *f, float a, float top, float scroll, void *ctx)
{
    (void)top; (void)scroll; (void)ctx;          // (laid out from the glass: safe mode's three don't fit the centred block)
    float px, py;
    const int down = fig_alert_pressed(&px, &py) ? btn_at(px, py) : -1;
    const bool noOff = !fig_has(FIG_HW_POWER_OFF);     // (the CrowPanel runs while it has 5 V: Lock instead of Turn off)
    const fig_button_t B[] = {
        [B_LEAVE] = { .icon = FIG_ICON_RESTART, .label = TR("Leave safe mode"), .kind = FIG_BTN_TONAL },
        [B_RESTART] = { .icon = FIG_ICON_RESTART, .label = TR("Restart"), .kind = FIG_BTN_TONAL },
        [B_OFF] = { .icon = noOff ? FIG_ICON_LOCK : FIG_ICON_POWER, .label = noOff ? TR("Lock") : TR("Turn off"), .kind = FIG_BTN_FILLED },
    };
    for (int i = first(); i <= B_OFF; i++) fig_button_draw(f, a, &B[i], BX, btn_y(i), BW, btn_h(), FIG_RADIUS_FULL(btn_h()), 1, down == i);
}

static void close_menu(void *ctx) { open_ = false; }

static void content_tap(float x, float y, void *ctx)
{
    const int i = btn_at(x, y);
    if (i < 0) return;
    fig_sfx(FIG_SFX_CLICK);
    extern void fig_restart_safe(bool on);
    if (i == B_LEAVE) { open_ = false; fig_restart_safe(false); return; }        // out of it, the streak cleared
    if (i == B_OFF && !fig_has(FIG_HW_POWER_OFF)) { extern void fig__lock_now(void); open_ = false; fig_alert_close(); fig__lock_now(); return; }
    pending = i == B_OFF ? PW_OFF : PW_RESTART;
    at = fig_now() + 1.2;
    open_ = false;
    fig_confirm_show(true, i == B_OFF ? TR("Turning off") : TR("Restarting"), NULL);
}

void fig_power_menu(void)
{
    if (open_ && fig_alert_up()) return;
    // an app's alert (an approval) is put away unanswered, as a swipe would: it stays pending in the app
    if (!open_) fig_alert_put_away();
    fig_dialogs_close_now();
    open_ = true;
    fig_alert_t A = { .app = NULL, .icon = -1, .content_h = FOOT - 64, .draw_content = draw_content, .dismiss_only = true,
                      .on_content_tap = content_tap, .on_dismiss = close_menu, .on_swiped = close_menu };
    fig_alert_open(&A);
}

bool fig_power_menu_up(void) { return open_ && fig_alert_up(); }
void fig_power_menu_close(void) { if (fig_power_menu_up()) fig_alert_close(); open_ = false; }

/// The frame loop, every frame: runs a chosen restart or power-off once its confirmation has shown.
void fig_power_step(void)
{
    if (!pending || fig_now() < at) return;
    int p = pending;
    pending = PW_NONE;
    if (p == PW_OFF) board_power_off();
    else esp_restart();
}
