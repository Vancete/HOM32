// What the buttons do (buttons.c): each one's press, two presses and hold, the user's in Settings › Buttons. os.c reads
// the buttons themselves and carries it out.
#pragma once
#include <stdbool.h>
#include <stdint.h>

enum { SB_TOP, SB_BOTTOM, SB_SIDE, SB_COUNT };           // as board.h calls them; what a person reads: fig__button_name
enum { SB_PRESS, SB_TWICE, SB_HOLD, SB_GESTURES };
enum { DO_NOTHING, DO_HUB, DO_CLOCK, DO_QS, DO_OFF, DO_POWER, DO_NOTES, DO_PANEL, DO_LIGHTS, DO_THING };   // LIGHTS: all of them off; THING: on or off
typedef struct { uint8_t what; char id[24]; } button_does_t;                           // id: DO_THING's (fig_things.h)

button_does_t fig__button_does(int button, int gesture);
/// DO_LIGHTS and DO_THING, done, with what came of it on the screen. quiet: no click (the screen was off).
void fig__button_switch(const button_does_t *d, bool quiet);
/// Settings has the page: a board with buttons of its own (a knob's press and hold are fixed).
bool fig__buttons_page(void);
void fig__buttons_sweep(void);
