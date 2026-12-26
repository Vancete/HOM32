// The device's own settings the system UI changes: volume (0…10, "vol"; settings_app.c) and brightness (1…8; bright.c),
// kept in settings and applied at boot.
#pragma once
#include "fig_nav.h"
#include <stdbool.h>
#include <stddef.h>

void fig_device_apply(void);
int fig_volume(void);
void fig_volume_set(int v);
/// The same without storing it (a slider being dragged: it stores on release).
void fig_volume_preview(int v);
void fig_mute_toggle(void);
/// What it is now: the user's, or the curve's while it goes by the hour (bright.c).
int fig_brightness(void);
/// By hand. While it goes by the hour: until the curve's next point.
void fig_brightness_set(int v);
void fig_brightness_preview(int v);
bool fig__brightness_by_hour(void);
/// How it goes by the hour, in words: "Off", "Now 5 of 8", "3 of 8 until 22:00".
void fig__brightness_words(char *out, size_t n);
/// The frame loop's: at boot, each frame with the screen on, as it comes on, and the page's memory once it has left.
void fig__brightness_init(void);
void fig__brightness_step(double tn);
void fig__brightness_wake(double tn);
void fig__brightness_sweep(void);
/// The one colour of what is on, chosen or to be pressed (colour_ui.c; Settings › Display › Colour), kept as its seed
/// ("seed"): read at boot; its name (NULL: a seed that isn't one of the page's); a disc of it, of the seed ctx points to or
/// of the one chosen; and the page's memory once it has left.
void fig__colour_init(void);
const char *fig__colour_name(void);
void fig__colour_disc(const fig_xf_t *f, float a, float cx, float cy, float size, void *ctx);
void fig__colour_sweep(void);
/// Each frame, from the frame loop: a block that n screens share, given back once none of them is on the stack and nothing has
/// moved there for half a second (the knob's and the lights' last frames still point into it).
void fig__page_sweep(void **block, const fig_screen_t *const *of, int n);
void fig__splash_start(bool tour);                       // splash.c: HOM32 and a ring while Wi-Fi brings the time, then the tour if asked
void fig__splash_frame(void);
void fig__settings_sweep(void);                          // settings_app.c
void fig__datetime_sweep(void);                          // datetime_ui.c
void fig__system_sweep(void);                            // recovery_ui.c
/// The screen-off timer (Settings › Display › Screen off after): seconds with no touch or press before the screen
/// locks (10, 15, 30, 60, 300; 15 by default, as Wear). 0: never; after a minute the clock comes back (os.c).
/// The harness's scenarios that don't set "scr.off" stay on and don't rest.
int fig_screen_off_after(void);
void fig_screen_off_after_set(int s);
/// Never off: where the clock is drawn now, px from its place: 3 at most each way (0 when the screen goes off).
void fig__screen_drift(float *dx, float *dy);

// the power menu (power.c) and the lock (os.c), for the OS's own code
bool fig_power_menu_up(void);
void fig_power_menu_close(void);
void fig_power_step(void);
