// The Zigbee side of the hub: one network of its own, the devices in it, and a driver of fig_things.h that shows them.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "drivers.h"
#include "fig_err.h"

typedef enum {
    ZB_NONE,                             // this board has no such radio
    ZB_OFF,                              // no network yet: the first pairing makes one
    ZB_LISTENING,                        // looking for the best channel
    ZB_STARTING, ZB_ON,
    ZB_FAILED,                           // .error
} zb_state_t;
typedef struct {
    zb_state_t state;
    fig_err_t error;
    int channel;
    uint16_t pan;
    int devices;                         // devices, not things: a double switch is one
    double open_until;                   // devices may join until then (0: not now)
} zb_net_t;

/// Once, with the app: the devices it knows, and the network when there is one.
void zb_init(void);
/// The services phase of every frame.
/// When (fig_now()) it wants the next one, with the screen off too; 1e30: when something is heard.
double zb_frame(void);
const zb_net_t *zb_net(void);
/// Bumps with the state, the devices, and how far a new one is.
uint32_t zb_version(void);

/// Devices may join for some seconds (0: no more). Makes the network first when there is none.
fig_err_t zb_open(int seconds);
/// The network and its devices forgotten. The device may restart.
void zb_reset(void);

/// One that stopped answering asked again now, not at its next turn (its page opens).
void zb_look(const char *id);

/// Drivers were installed or removed (drivers.c): each device looks for its own again, and starts anew when it's another.
void zb_drivers_changed(void);
/// How many devices use it.
int zb_driven(const drv_t *v);

/// The devices that came since the pairing page opened (zb_new_clear), newest first.
typedef struct { char id[24]; const char *maker, *model; int pct; bool ready, failed; } zb_new_t;
int zb_new_count(void);
bool zb_new_at(int i, zb_new_t *out);
void zb_new_clear(void);
