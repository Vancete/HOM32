// The Tall face (sys/tall.c; design/os/face-model.md §2): the time as large as the glass, and the values it takes turns with.
#pragma once
#include <stdbool.h>
#include <stddef.h>

#include "figos.h"

typedef struct { fig_color_t ink, accent, dim, needs; } tall_colours_t;       // the face's own (face.c)

/// The face through f at alpha a: its page, the roll, the colon.
void fig__tall_draw(const fig_xf_t *f, float a, const tall_colours_t *c);
/// Each frame; visible: it shows, with nothing over it. Not visible, it goes back to the time.
void fig__tall_step(float dt, bool visible);
/// A tap: the next value, or the time after the last. False: it shows the time alone.
bool fig__tall_next(void);
/// The settings read again (after a console "set face.show …").
void fig__tall_reload(void);
/// "The time only", "The time and 2 values": Settings › Clock shows.
void fig__tall_line(char *out, size_t n);
/// The weather (hub/weather.h) takes its turn too, or no longer.
bool fig__tall_has_weather(void);
void fig__tall_weather(bool on);
/// Every frame: the page's rows given back once it has left.
void fig__tall_frame(void);
extern const fig_screen_t FIG_SCREEN_CLOCK_SHOWS;
