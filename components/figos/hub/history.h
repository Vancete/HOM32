// What the devices measured (hub/history.c): their temperature, humidity and watts, kept on flash as long as the user says.
//
// Two rings a value: the last 24 hours, a mean every ten minutes; and, when more is kept, every hour's lowest and highest
// for 7 or 30 days. All of it is on the frame loop.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "fig_things.h"

#define HIST_NONE INT16_MIN              // nothing heard then
#define HIST_SLOT_S 600                  // a mean every ten minutes
#define HIST_DAY 144                     // of them in 24 hours
#define HIST_WHATS (FIG_THING_TEMPERATURE | FIG_THING_HUMIDITY | FIG_THING_POWER)

void hist_init(void);
/// Each frame, the screen off too. The time (fig_now()) it wants to run at next; 1e30: whenever.
double hist_frame(void);

/// How many days are kept: 0 (off), 1, 7 or 30.
int hist_days(void);
void hist_days_set(int days);
/// Whether a device's values are kept (all are, until the user says otherwise).
bool hist_kept(const char *id);
void hist_keep(const char *id, bool on);
/// Everything kept, erased; or one thing's, which is out of the home.
void hist_erase(void);
void hist_forget(const char *id);
/// Bumps when something was kept, erased or chosen.
uint32_t hist_version(void);
/// Something isn't kept for want of room: more values than there are places, or the flash is full.
bool hist_full(void);
/// Bytes on flash.
int hist_used(void);

/// Whether anything of it is kept (an index in memory: cheap).
bool hist_any(const char *id, int what);
/// Whether the ten minutes that are over are written, of every value (one goes a frame: with the screen off, that takes a while).
bool hist_settled(void);
/// A kept number as the value it stands for.
float hist_value(int what, int16_t v);
/// The last 24 hours, v[HIST_DAY - 1] the newest; *last: its slot (the time divided by HIST_SLOT_S). False: nothing kept.
bool hist_day(const char *id, int what, int16_t v[HIST_DAY], uint32_t *last);
/// The hours' lowest and highest, v[hours - 1] the newest; *last: its hour (the time divided by 3600). False: nothing kept.
bool hist_hours(const char *id, int what, int16_t (*v)[2], int hours, uint32_t *last);
/// The lowest and highest of the last 24 hours, the value now with them. False: there is none.
bool hist_range(const fig_thing_t *t, int what, float *lo, float *hi);

// ----- history_ui.c -----

/// A device's values over time.
void hub_history(const char *id);
/// Its row on the device's page: the lowest and highest of the day. False: it measures nothing.
bool hub_history_line(const fig_thing_t *t, char *out, int n);
/// A value in words: "21.4°", "48 %", "1250 W".
void hist_words(int what, float v, char *out, int n);
/// Settings › History's second line.
void hist_line(char *out, int n);
void hub_history_frame(void);
