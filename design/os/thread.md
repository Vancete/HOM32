# Thread on this hub: a review

December 2026. Nothing built. The question: the ESP32-C6's radio does Zigbee and Thread; can the hub have both?

**In short: not both at once on this chip, and Thread alone would open almost no device.** The way that makes sense is to
reach Thread and Matter devices over Wi-Fi, through something in the house that already is their controller.

## What was found

| Question | Answer |
| --- | --- |
| Does the C6 do Thread? | Yes. OpenThread is in ESP-IDF 5.5 and the radio is the same one |
| Zigbee and Thread at the same time? | Espressif's example for it, `ot_zb_multipan` (ESP-IDF 5.5.6 and later; this firmware is on 5.5.2), needs a **second chip** as the radio, over a serial line, and both networks on the same channel. On one C6 there is no supported way |
| A border router on the C6 alone? | It runs. Espressif's example says it does so "with a significant impact on performance" and recommends two chips; its staff measured more than 30 % of the 802.15.4 packets lost "in some environments", with Wi-Fi on the same antenna |
| What would Thread bring by itself? | Little. Thread only carries messages; what tells a lamp to turn on is Matter (or HomeKit) on top of it |
| A Matter controller here? | Espressif's example is built and tested on the ESP32-S3 with external RAM. This board has none |

## What it takes, measured

A firmware with nothing but OpenThread (a full Thread device, no border router, no Matter), built with ESP-IDF 5.5.2 for the C6
and optimised for size:

| | Flash | RAM fixed |
| --- | --- | --- |
| OpenThread's library | 217 KB | 23 KB |
| its task's stack (the example's) | | 10 KB |

Flash is there: a slot has 1.5 MB free. RAM isn't the first obstacle either: the hub has about 150 KB free with Zigbee and Wi-Fi
up. What comes on top is: the border router, the service registry, and Matter with its certificates and a session for each device.
None of that was measured. Espressif recommends external RAM for it.

## The ways, best first

1. **Through a controller in the house**, over Wi-Fi: Home Assistant, or a commercial hub with Thread and Matter and a local
   interface. Its devices appear here as things of another driver (`fig_things.h`), beside the Zigbee ones. No radio is
   shared, it costs a TLS connection of RAM, and it brings Matter over Wi-Fi as well as over Thread.
2. **A second chip** (an ESP32-H2 or C6 wired to the board's serial pins) as Thread's radio, with ESP-IDF 5.5.6 or later. The
   supported way to have both. It is hardware to add, and Matter is still missing.
3. **A firmware for each**, Zigbee or Thread, kept on the memory card and installed one at a time. The other network's devices
   stop while it runs: good to try things, not to live with.
4. Both on this chip's one radio, or a Matter controller on it: no.

## Sources

- Zigbee and Thread together: <https://github.com/espressif/esp-idf/blob/v5.5.7/examples/openthread/ot_zb_multipan/README.md>
- The border router's example: <https://github.com/espressif/esp-idf/blob/v5.5.2/examples/openthread/ot_br/README.md>
- Packets lost on one chip: <https://github.com/espressif/esp-thread-br/issues/224>; RAM: <https://github.com/espressif/esp-thread-br/issues/220>
- Wi-Fi and 802.15.4 on one antenna: <https://docs.espressif.com/projects/esp-idf/en/v5.5.7/esp32c6/api-guides/coexist.html>
- What Thread is and isn't: <https://www.home-assistant.io/connectivity/thread/>
- Matter's controller: <https://github.com/espressif/esp-matter/tree/main/examples/controller>
