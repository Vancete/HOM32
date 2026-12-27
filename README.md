<h1 align="center">HOM32</h1>

<p align="center">
A small home hub with a touch screen, on the Waveshare ESP32-C6-Touch-AMOLED-2.16.<br>
It needs no cloud, no account and no phone: the devices, their rooms and their controls are on the glass.
</p>

<p align="center">
<a href="docs/getting-started.md"><b>Get started</b></a> ·
<a href="design/os/hub.md"><b>How it works</b></a> ·
<a href="docs/known-issues.md"><b>Known issues</b></a> ·
<a href="AGENTS.md"><b>AGENTS.md</b></a>
</p>

<p align="center">
<img src="docs/images/hub.png" width="760" alt="Six screens: the clock, the devices by room, a light's brightness and white, a thermostat, a device being added, and the keyboard for a Wi-Fi password">
</p>

HOM32 is a Zigbee coordinator. It makes the network, lets devices in, and shows them by room: lights, plugs, blinds,
thermostats, and sensors for temperature, doors, motion, water and smoke. A tap switches a light; holding it opens its page.
Water or smoke turns the screen on and rings until somebody answers.

## Built on figOS

HOM32 is made from [figOS](https://github.com/lcoutodemos/figOS), an operating system for small touch screens that looks and moves
like Wear OS, by the figOS authors, under the Apache License 2.0. HOM32 is a modified version of it with a name of its own: the
figOS project didn't make it and doesn't endorse it.

| From figOS | HOM32's own |
| --- | --- |
| the base: the frame loop, navigation, drawing, text, settings, the store, power, recovery, Wi-Fi | the Zigbee hub: devices, rooms, their pages, alarms |
| components: lists, dialogs, buttons, the pill slider, the circular controls, the top bar, the loader | the port to the ESP32-C6: a renderer without a frame buffer, the board's drivers |
| the tools: the simulator, the tests, flashing over USB | the clock that fills the glass, the buttons the user sets, brightness by the hour, the two languages |

figOS's apps, its launcher and its set-up from a phone are not here: this firmware does one thing. What came from figOS keeps its
names in the code: the folder `components/figos`, the prefix `fig_`, the variables `FIGOS_*`.

**It is a first version.** Two kinds of real device have been paired with it, a Sonoff thermometer and a smart plug; every other kind was only played by the
simulator. [docs/known-issues.md](docs/known-issues.md) lists what isn't verified and what isn't built.

## Using it

| | |
| --- | --- |
| Swipe up from the clock, or the left or the right button | the devices |
| Tap a device | switches it, or opens its value |
| Hold a device | its page: brightness, history, name, room, Remove |
| A device › History | its temperature, humidity or watts over the last 24 hours, 7 days or 30 days; a finger on the curve reads it |
| The button at the top of the devices | the rooms |
| Add device | lets devices in for three minutes, while the page shows |
| Swipe right or down from the clock | the notifications, quick settings |
| A yellow edge that swells round the clock | something needs you, such as a device's battery at 15 % or less: swipe right to see what, and it stops |
| Settings › Clock shows | what takes turns with the time: the date, a thermometer's temperature or humidity, the lights that are on, the weather |
| Settings › Weather | a city, looked for by its name: its weather now and the next five days |
| Settings › HOM32.link | the devices and their history on a web page too, if you want it: the page gives a code, and it is typed there |
| Swipe right | back |
| Middle button | the clock, and from the clock the devices |
| Settings › Buttons | what each button does, pressed, pressed twice or held: a light or a plug on and off too |
| Settings › History | how long the measurements are kept, and of which devices |
| Settings › Language | English or Spanish |

Wi-Fi is for the time and, if you pick a city, its weather, which comes from [Open-Meteo.com](https://open-meteo.com/) (free, without
an account, not for commercial use). It is joined in Settings › Wi-Fi, by typing the password on the screen, or from a computer over USB.

## Run it on your computer

The simulator is the same firmware compiled for Windows or macOS, with made-up Zigbee devices that send what real ones send.

```bash
bin/hom32 doctor              # checks the tools and prints the command for anything missing
bin/hom32 sim                 # the hub in a window: the mouse is the finger, Up/Down the buttons
bin/hom32 dev zb add bulb     # from another terminal: a bulb that wants to join
bin/hom32 sim h1-devices      # a scripted run, headless: shots, a contact sheet, a GIF, the frame budgets
```

On Windows, run the same commands as `bin\hom32 …`. Linux builds, but it is mostly untested.

## Put it on the board

With ESP-IDF 5.5.2 and the board on USB:

```bash
bin/hom32 doctor --board      # checks ESP-IDF
bin/hom32-board flash         # builds for the board on USB and flashes it
bin/hom32-board wifi          # joins a Wi-Fi network over the same cable (or do it on the screen)
```

The first flash replaces the factory firmware. [docs/recovery.md](docs/recovery.md) says how to keep a copy of it.

| Board | |
| --- | --- |
| **[Waveshare ESP32-C6-Touch-AMOLED-2.16](https://docs.waveshare.com/ESP32-C6-Touch-AMOLED-2.16)** | the hub's: a square 480 × 480 AMOLED, an 802.15.4 radio (Zigbee), three buttons, a speaker, a clock, a memory card slot |
| Waveshare ESP32-S3-Touch-AMOLED-1.75C, Elecrow CrowPanel 1.28" | figOS's first two boards. The firmware still builds for them, but they have no radio for devices |

## Documentation

- [Getting started](docs/getting-started.md): the tools, the simulator, flashing, Wi-Fi, the first device.
- [Drivers](docs/drivers.md): a text file for a device that strays from the standard, Tuya's among them.
- [How the hub works](design/os/hub.md): its screens, its Zigbee side, what comes next.
- [The weather](design/os/weather.md): where it comes from, what is sent for it.
- [HOM32.link](design/os/link.md): the home on a web page: how a hub is linked, what is sent, who can read it.
- A review, nothing built: [Thread](design/os/thread.md).
- [The board](design/os/esp32-c6.md): drawing without a frame buffer, memory, flash.
- [Recovery](docs/recovery.md): safe mode, crashes, resets, reflashing.
- [Known issues](docs/known-issues.md): what isn't verified, what isn't built, the hardware's limits.
- [AGENTS.md](AGENTS.md): how the code is laid out, its rules, the toolkit and the scenarios, for coding agents and people.
- [Components](docs/components.md), [Patterns](docs/patterns.md) and [the design notes](design/README.md).
- [CONTRIBUTING.md](CONTRIBUTING.md) and [SECURITY.md](SECURITY.md).

## What's here

```
components/figos/   hub/ (the hub: its screens, Zigbee), core/ (boards, drawing, text, audio, settings, Wi-Fi, console),
                    ui/ (the toolkit), sys/ (the system's screens), include/ (the headers: figos.h)
main/               starts it
bin/hom32           the simulator, the checks, an MCP server, the web flasher
bin/hom32-board     the board over USB: flash, Wi-Fi, settings, screenshots, logs, recovery
tools/host/         the simulator and the tests: scenarios, goldens, the made-up Zigbee devices
tools/figos/        the boards' profiles
web/                the web flasher (Chrome or Edge; not yet tested against a board)
```

The version is in `components/figos/core/fig_version.h` (0.1.0). In 0.x any release can change behaviour. Flashing a new
firmware keeps the settings, the network and its devices.

## Licence and credits

The code is under the Apache License 2.0 (`LICENSE`). The third-party work in it is listed in `NOTICE`, and the names it uses
in `TRADEMARKS.md`.

This project is not affiliated with, endorsed by or sponsored by Google, Espressif, Waveshare or the Connectivity Standards
Alliance. Their names are used only to say what this runs on, works with or is modelled on.

- [figOS](https://github.com/lcoutodemos/figOS), by the figOS authors, under the Apache License 2.0: the base HOM32 is made from, and most of its components.
- ESP-IDF and ESP-Zigbee-SDK (`esp-zigbee-lib`), by Espressif, fetched by the ESP-IDF component manager and not included.
- Google Sans Flex, by Google, under the SIL Open Font License 1.1 (`components/figos/assets/fonts/OFL.txt`).
- Mona Sans and Monaspace Neon, by GitHub, under the SIL Open Font License 1.1 (`components/figos/assets/`).
- Material Symbols icons, by Google, under the Apache License 2.0 (`components/figos/ui/APACHE-2.0.txt`).
- Jetpack Compose and Android, by The Android Open Source Project, under the Apache License 2.0: the springs, the fling
  decay and the velocity tracker follow their algorithms.
- stb_truetype, by Sean Barrett, public domain or MIT; cJSON, by Dave Gamble and contributors, MIT.
