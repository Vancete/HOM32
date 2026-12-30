// The energy a plug has let through (hub/energy.c): its own counter, in kWh, which goes on when the hub is off, kept once a
// day on flash for a year, so that today's and each day's can be told. All of it is on the frame loop.
//
// It follows Settings › History: with nothing kept, or not this device's, there is its counter and no days.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define NRG_DAYS 366                     // a year of days, and the one before them
#define NRG_NONE UINT32_MAX              // not known at that day's end

/// Each frame, the screen off too. The time (fig_now()) it wants to run at next; 1e30: whenever.
double nrg_frame(void);
/// What went through since midnight, in kWh (the first day: since the hub began to count). False: not known.
bool nrg_today(const char *id, float *kwh);
/// The counter at the end of each day, in hundredths of a kWh, the newest last: *last, its day (days since 1970, by the clock
/// here), as it is now. A counter that began again goes on here from where it was. heap_caps_free; NULL: nothing kept.
uint32_t *nrg_days(const char *id, int *n, int32_t *last);
/// Bumps with today's, and when a day was kept or erased.
uint32_t nrg_version(void);
int nrg_used(void);                      // bytes on flash
void nrg_forget(const char *id);
void nrg_erase(void);
/// A number of kWh as it is said: "1.24", "564.1", "12034".
void nrg_words(float kwh, char *out, int n);
/// For the console's `history`.
void nrg_say(void);
#ifdef HOST
void nrg__restart(void);                 // the simulator's power cut
void nrg__make_up(int days);
#endif
