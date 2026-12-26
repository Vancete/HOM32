# Known issues

The hub is at its first version. This page lists what the hardware can't do, what has not been checked on a board, and what
is not built yet.

## Not yet verified on a board

On the Waveshare ESP32-C6-Touch-AMOLED-2.16, the hub's board:

- **Every kind of Zigbee device but one.** A Sonoff SNZB-02DR2 thermometer was paired on 2026-12-25: known in six seconds, it
  reported with Wi-Fi up, and it was there again after a restart. Lights, plugs, blinds, thermostats, and the door, motion, water
  and smoke sensors were only tested in the simulator, with made-up ones.
- **How long a device stays**: days on the network, far from the hub, and through a plug that repeats. (The thermometer stayed the
  first eleven and a half hours, with Wi-Fi up, and no memory was lost.)
- **The three buttons** pressed by hand: the checks drove them from the console. That the left one is BOOT and the right one the
  third, as Settings › Buttons names them, wasn't checked either. (A finger has moved through the screens and typed on the
  keyboard.)
- **Zigbee and Wi-Fi at the same time under load.** With both up and one thermometer nothing was lost that showed.
- Writing to a memory card (reading one works), a battery (charging, its percent, how long it lasts), the motion sensor's x and y, the corner's radius on the
  glass itself. The board's profile (`tools/figos/profiles/`) says what was checked.

On the two ESP32-S3 boards this firmware has only been built and run in the simulator.

Tools: the web flasher (`web/`) has not been tested against a board. It checks a release against its own manifest, not who
published it: open only releases you built yourself. Linux builds the simulator, and is mostly untested.

## What the hub doesn't do yet

- **Colour**: a colour bulb has its brightness and its white, not its hues.
- **Tuya's own protocol**: devices that call themselves `TS0601` join, and show nothing.
- **Remotes and wall buttons** join, and what they press does nothing.
- **Automations, scenes and groups.**
- **Thread and Matter**, and anything over Wi-Fi: a web page, Home Assistant, a voice assistant.
- **Updates over the air**, of the hub or of its devices. Firmware goes over the USB cable.
- [design/os/hub.md](../design/os/hub.md) says what each would take.

## Hardware limits

- **ESP32-C6: no PSRAM.** About 150 KB are free with Zigbee and Wi-Fi running. Whole screens that move run at 20 to 35 frames a
  second; what moves in a box of its own at 52. `bin/figos dev --target board film` and `bin/figos-board stale` don't work on
  it: it keeps no copy of the frame.
- **Movements show diagonal breaks** on the C6's panel, which can't be waited for ([design/os/esp32-c6.md](../design/os/esp32-c6.md)).
- **One antenna** for Wi-Fi and Zigbee, which take turns.
- **A screen that never goes off** (Settings › Display) can keep a mark of the clock in time, as any AMOLED. figOS moves the clock by a
  few pixels over the minutes, which softens it and doesn't rule it out. A low level at night (By the hour, on the same page)
  helps more.
- **No vibration motor**: alarms use sound.
- **The ESP32-S3 boards have no 802.15.4 radio**, so their hub has no devices.
- There is no low-battery cutoff: figOS doesn't turn a board off when its battery runs low.

## Tests

- The budgets `smooth`, `no stalls` and `OS motion` scale the computer's drawing time by one factor, fitted on another
  computer (a 14-inch MacBook Pro) and another board. They are warnings unless `FIGOS_HOST_TIMING=strict`. The board is the real
  judge.
- On Windows the simulator doesn't check task stacks.
- Only the 466 px build has goldens; the C6's and the CrowPanel's scenarios check everything else.
