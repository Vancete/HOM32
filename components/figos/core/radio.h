// The 802.15.4 radio's scan, the OS's side (fig_radio.h is the apps').
#pragma once
#include "fig_radio.h"

/// Each frame: the scan's news into what apps read (core/radio.c).
void fig__radio_frame(void);
void fig__radio_init(void);
/// The Zigbee stack has the radio (hub/zb_port.c): no scan can run beside it.
extern volatile bool fig__radio_taken;
/// What network a MAC frame belongs to (core/radio.c; tested by figos-host sys-test).
bool radio_parse(const uint8_t *f, int n, int channel, int rssi, fig_radio_net_t *o, uint16_t *src);
