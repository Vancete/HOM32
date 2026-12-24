// The IEEE 802.15.4 radio (FIG_HW_RADIO), the one Zigbee and Thread run on: a scan of its sixteen channels, 11 to 26. For
// each it measures how loud the channel is, asks for beacons as a Zigbee device looking for a network does, and listens;
// what it hears says which networks are in reach, of which kind, and how strong. About four seconds in all. It is the
// first step of a home controller: which channel to put its own network on, and which networks are there already.
//
// One scan at a time, for whoever asks; everyone reads the same result.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "fig_err.h"

#define FIG_RADIO_CHANNELS 16                // channel 11 is [0]
#define FIG_RADIO_FIRST 11
#define FIG_RADIO_NETS 24

typedef enum { FIG_RADIO_OTHER, FIG_RADIO_ZIGBEE, FIG_RADIO_THREAD } fig_radio_kind_t;
typedef struct {
    uint8_t kind;                            // fig_radio_kind_t
    uint8_t channel;
    uint16_t pan;                            // its PAN id
    int8_t rssi;                             // the strongest of its devices heard, dBm
    bool joinable;                           // it lets devices join now (Zigbee's beacon says so)
    bool has_ext;
    uint8_t ext[8];                          // its extended PAN id, most significant byte first
    char name[17];                           // Thread networks have one
    uint8_t heard;                           // how many different devices of it were heard (255: at least)
} fig_radio_net_t;
typedef struct {
    bool running;
    uint8_t done;                            // channels finished, 0…16
    int8_t level[FIG_RADIO_CHANNELS];        // the loudest on each channel, dBm (FIG_RADIO_QUIET: not measured)
    fig_radio_net_t net[FIG_RADIO_NETS];     // strongest first
    int n;
    double at;                               // fig_now() when it finished (0: never)
    fig_err_t error;
} fig_radio_scan_t;
#define FIG_RADIO_QUIET (-128)

/// Start a scan (FIG_OK; also when one runs already), or FIG_ERR_UNSUPPORTED, _BUSY (a Zigbee or Thread stack has the
/// radio), _NO_MEM.
fig_err_t fig_radio_scan(void);
/// The scan as it goes, and then its result. Never NULL.
const fig_radio_scan_t *fig_radio_last(void);
/// Bumps when that changes.
uint32_t fig_radio_version(void);
/// The channel for a network of one's own: quiet, with few others on it; of equals one of 15, 20 and 25, which fall
/// between Wi-Fi's usual channels. 0: no scan yet.
int fig_radio_best(void);
const char *fig_radio_kind_name(int kind);
