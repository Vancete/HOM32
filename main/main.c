// figOS on the Waveshare ESP32-S3-Touch-AMOLED-1.75C, the Elecrow CrowPanel 1.28 and the Waveshare ESP32-C6-Touch-AMOLED-2.16
// with its reference apps (apps/: Timer, Lamp (the CrowPanel's), Orbit, Pomodoro, 2048, Level, Weather, Tilt Maze,
// Controller, Notes, Home and Files (the ESP32-C6's), and Sample UI, every component in use: 11 or 12 of the 32 an OS
// holds, built-in and installed).
// A product built on figOS has a main of its own that registers its apps as well.
#include "figos.h"
#include "tiltmaze.h"
#include "controller.h"
#include "notes.h"
#include "weather.h"
#include "level.h"
#include "tiles.h"
#include "pomodoro.h"
#include "timer.h"
#include "playground.h"
#ifndef FIG_BOARD_WS_C6_216
#include "lamp.h"
#endif
#include "orbit.h"
#if FIG_BOARD_WS_C6_216
#include "home.h"
#include "files_app.h"
#endif

void app_main(void)
{
#if FIG_BOARD_WS_C6_216                   // (the one with an 802.15.4 radio and a card slot: their .needs)
    fig_app_register(&HOME_APP);
#endif
    fig_app_register(&TIMER_APP);
#ifndef FIG_BOARD_WS_C6_216               // (not in that build at all: main/CMakeLists.txt)
    fig_app_register(&LAMP_APP);          // (only on a board with LEDs: its .needs)
#endif
    fig_app_register(&ORBIT_APP);
    fig_app_register(&POMODORO_APP);
    fig_app_register(&TILES_APP);
    fig_app_register(&LEVEL_APP);
    fig_app_register(&WEATHER_APP);
    fig_app_register(&TILTMAZE_APP);
    fig_app_register(&CONTROLLER_APP);
    fig_app_register(&NOTES_APP);
#if FIG_BOARD_WS_C6_216
    fig_app_register(&FILES_APP);
#endif
    fig_app_register(&PLAYGROUND_APP);
    fig_run();
}
