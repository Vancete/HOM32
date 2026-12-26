// The device's own settings the system UI changes: volume (0…10) and brightness (1…8), kept in settings ("vol",
// "bright") and applied at boot.
#pragma once
#include <stdbool.h>

void fig_device_apply(void);
int fig_volume(void);
void fig_volume_set(int v);
/// The same without storing it (a slider being dragged: it stores on release).
void fig_volume_preview(int v);
void fig_mute_toggle(void);
int fig_brightness(void);
void fig_brightness_set(int v);
void fig_brightness_preview(int v);
/// The screen-off timer (Settings › Display › Screen off after): seconds with no touch or press before the screen
/// locks (10, 15, 30, 60, 300; 15 by default, as Wear). 0: never; after a minute it rests, on the clock and dimmed (os.c).
/// The harness's scenarios that don't set "scr.off" stay on and don't rest.
int fig_screen_off_after(void);
void fig_screen_off_after_set(int s);
/// Never off: where the clock is drawn now, px from its place, within ±ax and ±ay (0 when the screen goes off).
void fig__screen_drift(int ax, int ay, float *dx, float *dy);

// the power menu (power.c) and the lock (os.c), for the OS's own code
bool fig_power_menu_up(void);
void fig_power_menu_close(void);
void fig_power_step(void);
