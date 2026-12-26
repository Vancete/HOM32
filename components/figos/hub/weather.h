// The weather of a city, from Open-Meteo (design/os/weather.md): what it is now and the next days, asked for every half hour
// while the screen is on. Nothing is asked until the user picks a city, and never where the home is. weather.c asks and reads,
// weather_ui.c has its page and the search of a city. All of it is on the frame loop.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "fig_place.h"

#define WX_DAYS 6
typedef struct {
    int32_t date;                        // days since 1 January 1970, in the city
    uint8_t code;                        // the WMO's, as wx_icon and wx_words take it
    int8_t rain;                         // the chance, %; -1: not known
    float hi, lo;                        // °C
} wx_day_t;
typedef struct {
    float temp, feels;                   // °C; feels NAN: not known
    int8_t humidity;                     // %; -1: not known
    uint8_t code;
    bool light;                          // the sun is up
    int32_t offset;                      // seconds the city is ahead of UTC
    int n;                               // the days, today first (when it was asked)
    wx_day_t d[WX_DAYS];
} wx_t;

void wx_init(void);
/// Each frame, the screen off too.
void wx_frame(void);
/// A city was picked. *out (NULL: never mind) is it.
bool wx_city(fig_place_t *out);
void wx_city_set(const fig_place_t *p);
/// No city: nothing is kept, and nothing asked any more.
void wx_off(void);
/// What was last heard, however old; NULL: nothing yet. wx_fresh: it is under three hours old.
const wx_t *wx_now(void);
bool wx_fresh(void);
/// When it was heard (time()), 0: the clock wasn't set.
long long wx_when(void);
/// Why the last question had no answer, in the user's language (NULL: it had one, or none was asked yet).
const char *wx_why(void);
/// Its page is open: asked again now unless it was just heard.
void wx_poke(void);
/// The date in the city now, as wx_day_t has it; -1: no one has set the clock.
int wx_today(void);
/// Bumps when any of the above changes.
uint32_t wx_version(void);

/// FIG_ICON_* and the words of a code; light: by day.
int wx_icon(int code, bool light);
const char *wx_words(int code, bool light);
/// "Madrid, 12°", "Madrid", "Pick a city": the line under its name in Settings and in Clock shows.
void wx_line(char *out, int n);

// ----- a city by its name -----

#define WX_FOUND 8
enum { WX_ASKING, WX_DONE, WX_FAILED };
typedef struct {
    int state, n;
    bool offline;                        // WX_FAILED: for want of Wi-Fi
    const char *why;                     // WX_FAILED: in English, for TR
    char name[49];                       // what was looked for
    struct { fig_place_t p; char where[104]; } at[WX_FOUND];       // where: "Comunidad de Madrid, España"
} wx_found_t;
/// Looks for it (the one before is forgotten). False: it couldn't.
bool wx_find(const char *name);
const wx_found_t *wx_found(void);        // NULL: nothing was looked for
void wx_find_end(void);

extern const struct fig_screen FIG_SCREEN_WEATHER;       // weather_ui.c
void hub_weather_frame(void);            // its sweep
