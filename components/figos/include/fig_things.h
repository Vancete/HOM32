// The home's things (its lights, plugs, blinds, sensors): one list for every app, whatever they speak. A driver (a Zigbee
// coordinator, a Thread border router with Matter, a bridge over Wi-Fi) reports the things it has and what they say, and
// carries out what apps ask of them; an app reads the list and asks. Neither knows the other.
//
//   app:     for (int i = 0; i < fig_things_count(); i++) { const fig_thing_t *t = fig_things_at(i); … }
//            fig_thing_set(t->id, FIG_THING_ON, 1);              // on; the list shows it at once, the driver's word follows
//   driver:  static const fig_things_driver_t ZB = { .id = "zb", .name = "Zigbee", .set = zb_set, .join = zb_join, … };
//            fig_things_driver(&ZB);                             // once, in its start
//            fig_thing_report(&ZB, &(fig_thing_t){ .id = "zb:00158d0001a2b3c4", .name = "Lamp", .kind = FIG_THING_LIGHT, … });
//
// All of it on the frame loop (a driver's own task hands its news over there).
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "fig_err.h"

#define FIG_THINGS_MAX 40

typedef enum {
    FIG_THING_PLUG, FIG_THING_LIGHT, FIG_THING_BLINDS, FIG_THING_THERMOSTAT,          // what acts
    FIG_THING_CLIMATE, FIG_THING_DOOR, FIG_THING_MOTION, FIG_THING_LEAK, FIG_THING_SMOKE,   // what only says
    FIG_THING_OTHER,                     // in the network, and nothing of it to show (a remote, a repeater)
} fig_thing_kind_t;

/// What a thing has: the bits of .has and .can, and the `what` of a change.
enum {
    FIG_THING_ON = 1 << 0,               // 0 or 1
    FIG_THING_LEVEL = 1 << 1,            // a light's brightness, 0…1
    FIG_THING_WARMTH = 1 << 2,           // a white light's, 0 cool … 1 warm
    FIG_THING_POSITION = 1 << 3,         // blinds: 0 closed … 1 open
    FIG_THING_TARGET = 1 << 4,           // the temperature a thermostat aims for, °C
    FIG_THING_TEMPERATURE = 1 << 5,      // °C
    FIG_THING_HUMIDITY = 1 << 6,         // %
    FIG_THING_ACTIVE = 1 << 7,           // a door open, motion now, water where it shouldn't be, smoke
    FIG_THING_POWER = 1 << 8,            // W
    FIG_THING_BATTERY = 1 << 9,          // %
    FIG_THING_ENERGY = 1 << 10,          // kWh, all that went through it since its counter began
};

typedef struct {
    char id[24];                         // the driver's, the same for ever ("zb:" and its address)
    char name[32];
    char room[20];                       // "" : none yet
    uint8_t kind;                        // fig_thing_kind_t
    uint16_t has, can;                   // what it has said so far; what can be asked of it
    bool reachable;
    bool on, active;
    float level, warmth, position, target, temperature, humidity, power, battery, energy;
    const struct fig_things_driver *driver;     // (the list's own)
    double seen;                         // fig_now() of its last report (the list's own)
} fig_thing_t;

/// What a driver knows of a thing beyond its values.
typedef struct {
    char maker[26], model[34];
    char file[24];                       // the driver file that says how it strays from its standard ("": none)
    int signal;                          // 0…255, -1 not known
    bool battery;                        // it runs on one
} fig_thing_about_t;

typedef struct fig_things_driver {
    const char *id, *name;
    /// Ask `id` for a value. FIG_OK: it's on its way (the list shows it now, and the next report says what came of it).
    fig_err_t (*set)(const char *id, int what, float v);
    /// Let new things join for some seconds (0: no more). NULL: it can't.
    fig_err_t (*join)(int seconds);
    /// Forget a thing (it leaves the network). NULL: it can't.
    fig_err_t (*forget)(const char *id);
    bool (*about)(const char *id, fig_thing_about_t *out);
} fig_things_driver_t;

int fig_things_count(void);
/// By room, then kind, then name. Good until the next report.
const fig_thing_t *fig_things_at(int i);
const fig_thing_t *fig_thing(const char *id);
/// Bumps with every change of the list or of a value.
uint32_t fig_things_version(void);

/// FIG_ERR_NOT_FOUND, FIG_ERR_UNSUPPORTED (it can't), FIG_ERR_OFFLINE (not reachable), or the driver's own.
fig_err_t fig_thing_set(const char *id, int what, float v);
/// The user's name and room for it, kept through restarts and over what its driver calls it. NULL: as it was. A name or a
/// room that is one of the hub's own words ("Light 2", "Kitchen") follows the language.
void fig_thing_name(const char *id, const char *name, const char *room);
/// Out of the home, with its name and room; its driver tells it to leave.
fig_err_t fig_thing_forget(const char *id);
/// What its driver knows of it: false when it says nothing.
bool fig_thing_about(const char *id, fig_thing_about_t *out);
/// Some driver can let things join; and ask them all to.
bool fig_things_can_join(void);
fig_err_t fig_things_join(int seconds);

void fig_things_driver(const fig_things_driver_t *d);
void fig_thing_report(const fig_things_driver_t *d, const fig_thing_t *t);
void fig_thing_gone(const char *id);

/// What a thing of that kind is called before it has a name ("Light").
const char *fig_thing_kind_name(int kind);
/// The usual rooms, for a list to choose from ("Kitchen"); NULL past the last.
const char *fig_thing_usual_room(int i);
/// Its state in a few words ("On, 60 %", "21.4 °C, 48 %", "Open"), and its icon.
void fig_thing_words(const fig_thing_t *t, char *out, int n);
int fig_thing_icon(const fig_thing_t *t);
