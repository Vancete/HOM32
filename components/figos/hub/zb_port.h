// The Zigbee stack as zigbee.c needs it: a coordinator that forms one network, lets devices in, says who came and what
// they sent, and carries frames out. What the frames mean is zigbee.c's: that way the simulator plays the devices with the
// very bytes a radio would bring (tools/host/src/zb_fake.c), and another stack or a radio on a wire would fit here too.
//   zb_port.c   the ESP32-C6 (esp-zigbee-lib); on a board with no such radio, nothing: zbp_supported is false
// Everything is called on the frame loop; news waits in a queue that zbp_next empties.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "fig_err.h"

#define ZB_MY_EP 1                       // the endpoint everything of ours comes from
#define ZB_DATA_MAX 100                  // a frame's payload: what fits in one packet, unfragmented

typedef enum {
    ZBE_UP,                              // the network is up: .channel, .pan
    ZBE_FAILED,                          // it isn't: .status a fig_err_t (FIG_ERR_NOT_FOUND: there is none stored)
    ZBE_PERMIT,                          // devices may join for .status seconds more (0: no longer)
    ZBE_JOINED,                          // a device is in and has its keys: .ieee, .nwk
    ZBE_HERE,                            // a device says where it is (again): .ieee, .nwk
    ZBE_LEFT,                            // it said it leaves: .ieee
    ZBE_ENDPOINTS,                       // the answer to zbp_endpoints: .status 0, .data the endpoints
    ZBE_CLUSTERS,                        // the answer to zbp_clusters: .status 0, .ep, .device, .data the server clusters, two bytes each
    ZBE_BOUND,                           // the answer to zbp_bind: .status 0
    ZBE_DATA,                            // a frame from .nwk (.ieee when it's known): .ep, .cluster, .lqi, .data
    ZBE_SENT,                            // a frame of ours: .status 0 it arrived, else it didn't
} zb_event_type_t;
typedef struct {
    uint8_t type, status, ep, lqi, channel;
    uint8_t len;
    uint16_t nwk, pan, cluster, device;
    uint64_t ieee;                       // 0: not known
    uint8_t data[ZB_DATA_MAX];
} zb_event_t;

bool zbp_supported(void);
/// The coordinator started: with channel 0 the network it had, else a new one on that channel. ZBE_UP or ZBE_FAILED follows.
fig_err_t zbp_start(int channel);
bool zbp_running(void);
/// The next piece of news, or false.
bool zbp_next(zb_event_t *e);
/// Its own address (once it's up).
uint64_t zbp_ieee(void);
fig_err_t zbp_permit(int seconds);
fig_err_t zbp_endpoints(uint16_t nwk);
fig_err_t zbp_clusters(uint16_t nwk, uint8_t ep);
/// A cluster of the device's bound to us: its reports come here.
fig_err_t zbp_bind(uint64_t ieee, uint16_t nwk, uint8_t ep, uint16_t cluster);
fig_err_t zbp_send(uint16_t nwk, uint8_t ep, uint16_t cluster, const uint8_t *data, int n);
fig_err_t zbp_leave(uint64_t ieee, uint16_t nwk);
/// The network forgotten, with its keys. The device restarts (it doesn't return) where the stack needs that.
void zbp_reset(void);
