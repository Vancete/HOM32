// The home hub: what this firmware is for. Its screens, on the frame loop:
//   hub.c      the devices by room (FIG_SCREEN_HUB, over the watch face), the rooms' blind, the face's values, and
//              the alarm for water and smoke
//   panel.c    the devices as cards, a room at a time: pages right of the watch face (the home's pager, sys/home.c)
//   control.c  a light's brightness and white, a blind's position, a thermostat
//   device.c   one device: its state, name, room, what it is, Remove
//   pair.c     Add a device; the Zigbee network's page and the radio's channels
//   drivers_ui.c  the drivers: those installed and those on the memory card
//   history_ui.c  a device's values over time, and Settings › History
//   link_ui.c  HOM32.link: the home on a web page (link.h)
//   rows.c     the rows those pages are made of
// and what's under them: zigbee.c (the devices as Zigbee knows them, a driver of fig_things.h) over zb_port.h (the stack),
// and history.c (what the devices measured, kept on flash).
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "figos.h"
#include "fig_radio.h"
#include "fig_things.h"

extern const fig_app_t HUB_APP;
extern const fig_screen_t FIG_SCREEN_HUB, FIG_SCREEN_PAIR, FIG_SCREEN_ZIGBEE, FIG_SCREEN_DRIVERS, FIG_SCREEN_HISTORY_SET;

// ----- hub.c -----

/// The services phase of every frame, the screen off too (os.c).
void fig__hub_frame(void);
/// The screen stays on: devices are being let in, or a code is there to be typed elsewhere.
bool fig__hub_keep_on(void);
/// Water or smoke, and nobody has answered yet.
bool fig__hub_ringing(void);
/// The lights that are on, off: all of them, or those of the room shown. How many there were; -1 when one wasn't told.
int hub_lights_off(bool all);
/// What a tap on a device does, in the list and on its card: it switches what switches, opens a blind's or a thermostat's
/// values, and the page of what only measures or isn't answering.
void hub_tap(const fig_thing_t *t);

// ----- panel.c: pages of the home's pager; a page is its place among them -----

/// How many there are: a page a room for every four devices of it. 0: a round glass, or no radio and no devices.
int hub_panel_pages(void);
/// Whose devices a page has ("": those in no room).
const char *hub_panel_room(int page);
/// Each frame of the home; at: the page that shows (fractional while it moves; under 0: the face). still: a finger's hold counts.
void hub_panel_step(float at, bool still);
void hub_panel_draw(int page, const fig_xf_t *f, float a);
void hub_panel_press(int page, float x, float y, bool down);
void hub_panel_tap(int page, float x, float y);

// ----- control.c, device.c -----

/// Whether a tap on it opens its page of values rather than switching it.
bool hub_opens(const fig_thing_t *t);
void hub_control(const char *id);
void hub_device(const char *id);

// ----- rows.c: a page of rows in one block of memory, made when the page opens and freed once it has left -----

enum { HUB_BUTTON, HUB_SUB, HUB_NOTE, HUB_CARD, HUB_CUSTOM };
typedef struct {
    uint8_t kind;
    int16_t tag;                         // the page's own: what a tap on it means
    int16_t h;                           // HUB_CUSTOM: its height
    fig_button_t b;
    char label[40], sub[120];
    void (*draw)(const fig_xf_t *f, float a, float w, float h, int tag);       // HUB_CUSTOM
} hub_row_t;
typedef struct {
    fig_list_t L;
    int n, max;
    bool footer;
    hub_row_t r[];
} hub_rows_t;

hub_rows_t *hub_rows_new(int max);
/// One that holds max rows from now on, scrolled as it was: made, or made anew when it was shorter. False: there is none.
bool hub_rows_grow(hub_rows_t **R, int max);
/// Emptied, with its header.
void hub_rows_begin(hub_rows_t *R, const char *head);
/// One more row; its index (the last one again when full). icon: FIG_ICON_* or -1; sub NULL: none.
int hub_row(hub_rows_t *R, int kind, int tag, int icon, const char *label, const char *sub);
/// Laid out; keep: where it's scrolled to stays.
void hub_rows_end(hub_rows_t *R, bool keep);
/// The tag of the button at (x, y): -1 none, HUB_FOOTER its bottom action.
#define HUB_FOOTER (-2)
int hub_rows_hit(hub_rows_t *R, float x, float y);
/// Freed and NULLed once `s` is off the stack (each frame).
void hub_rows_sweep(hub_rows_t **R, const fig_screen_t *s);

// each file's own sweep, called by fig__hub_frame
void hub_control_frame(void);
void hub_device_frame(void);
void hub_pair_frame(void);
void hub_drivers_frame(void);
