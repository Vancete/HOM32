<p align="center"><img src="docs/images/hom32-256.png" width="128" alt="HOM32"></p>
<p align="center"><a href="https://buymeacoffee.com/vancete"><img src="https://raw.githubusercontent.com/pachadotdev/buymeacoffee-badges/main/bmc-yellow.svg" alt="Buy Me a Coffee"></a></p>

<h1 align="center">HOM32</h1>

<p align="center">
A small home hub with a touch screen.<br>
It talks to your Zigbee devices directly: no cloud, no account and no phone needed.
</p>

<p align="center">
<a href="#what-it-does"><b>What it does</b></a> ·
<a href="#what-works-with-it"><b>Devices</b></a> ·
<a href="#try-it"><b>Try it</b></a> ·
<a href="docs/getting-started.md"><b>Get started</b></a> ·
<a href="docs/known-issues.md"><b>Known issues</b></a>
</p>

<p align="center">
<img src="docs/images/hub.png" width="860" alt="Eight screens: the clock, the devices by room, a lamp's brightness and white, a thermostat, a week of temperatures, the weather, the screen's brightness by the hour, and the clock with a yellow edge">
</p>

HOM32 turns the [Waveshare ESP32-C6-Touch-AMOLED-2.16](https://docs.waveshare.com/ESP32-C6-Touch-AMOLED-2.16), a small board with a square
touch screen and a Zigbee radio, into the hub of a home. Lights, plugs, blinds, thermostats and sensors join it directly, and everything is
done on its screen. When nobody is using it, it is a clock.

**It is an early version** (0.3.2). It runs on the real board, but few kinds of device have been tried with it yet
([which ones](#what-works-with-it)).

## What it does

**Your devices**

- **By room, with the names you give them.** A tap switches a light or a plug; holding a device opens its page.
- **Controls that fill the screen** for a light's brightness and white, for blinds and for a thermostat.
- **Adding one takes a tap**: Add device looks for three minutes, and what it finds appears on the screen, ready to be named.
- **Their history**: temperature, humidity and power use over the last 24 hours, 7 days or 30 days. Slide a finger along the chart to read it.
- **What a plug has used**, today and in all, if it counts it.
- **Drivers** for devices that don't follow the standard, many of Tuya's among them: a small text file on a memory card. [How they work](docs/drivers.md).

**Telling you**

- **Water or smoke** turns the screen on, says where it is, and rings until somebody answers.
- **A yellow edge** swells round the clock when something needs you: a device's battery is at 15 % or less, or it hasn't been heard for a day.
  Swipe right to see what it is.

**On the clock**

- **Your devices as cards**, one swipe to the left: four a page, a page for each room, with what they say now and a line of their last 24 hours.
- **The time fills the screen**, and can take turns with the date, a temperature, a humidity, how many lights are on, or the weather.
- **The weather** of the city you choose, now and for the next five days.

**The way you like it**

- **Three buttons** you choose the use of, pressed, pressed twice or held: the notifications, the clock, the cards, all lights off, one lamp on and off…
- **The brightness you set**, or a curve you draw for the whole day. The screen goes off by itself after a while, or never.
- **Six colours**, and **English or Spanish**.

## What works with it

| Device | On the hub |
| --- | --- |
| Lights | on and off, brightness, warm or cool white |
| Plugs | on and off, and the power they use and the kWh they have used if they measure them |
| Blinds and curtains | how far open they are |
| Thermostats and radiator valves | the temperature, and the one you want |
| Temperature and humidity sensors | their values and history |
| Door and motion sensors | open or closed, motion or none |
| Water and smoke sensors | their state, and the alarm |

Up to 40 devices. **Only two real models have been used with it so far**: Sonoff's SNZB-02DR2 thermometer and a TS011F smart plug. The rest has
been tested with simulated devices alone. If you try another one, tell us how it went.

## Your home on the web, if you want it

<p align="center">
<img src="docs/images/link.png" width="700" alt="HOM32.link in a browser: a made-up home's devices by room, with the last day of their temperatures and power use">
</p>

[HOM32.link](https://hom32.link) shows the devices and their history on a phone or a computer. Sign in with Google, type there the code that
the hub shows in Settings › HOM32.link, and that's all. It can be installed as an app, hold more than one hub, and be shared with other Google accounts. At first it only shows. If you
turn on **Web control** on that same page of the hub, your account and those you share the hub with can also switch lights and plugs, move blinds and set a thermostat from it.

Anyone with a HOM32 can use it, for free. It is a small service that the project's author runs on Google's free plan, which all the hubs share: on
a busy day it may stop until the next one, and then the hub sends what was missing. What you send is kept there, where its author, who
administers it, could see it, and with Web control on could switch your devices too. "Remove this hub", on the page, deletes it.
The page's own code isn't published yet.

## What leaves your home

Nothing needs the internet to work. With Wi-Fi on, this is all the hub asks for or sends:

| | When | To whom |
| --- | --- | --- |
| The time | whenever there is Wi-Fi | public time servers |
| Your city's position, for the weather | once you pick a city | [Open-Meteo](https://open-meteo.com/) |
| Your devices' names, rooms, values and history | once you link the hub to HOM32.link | [HOM32.link](#your-home-on-the-web-if-you-want-it), on Google's servers in Madrid |
| What you ask of a device from the web | only with Web control on | the same, on Google's servers in Belgium |

## What it doesn't do yet

- Automations, scenes and groups.
- Colours: a colour bulb has its brightness and its white.
- Remotes and wall buttons: they join, and pressing them does nothing.
- Matter and Thread, Home Assistant, voice assistants, or control from outside your home.
- Updates over the air: new firmware goes over the USB cable, and keeps your settings and devices.

[Known issues](docs/known-issues.md) has the rest, with what hasn't been checked and the hardware's limits.

## Getting around

| | |
| --- | --- |
| Swipe left from the clock, or press the right button | your devices as cards, a room a page; the button again is the next page |
| Swipe up from the clock, or press the middle button there | the list of devices, with Settings |
| Tap a device · hold it | switch it or open its value · its page |
| Swipe right | back; from the clock, the notifications |
| Left button | the notifications |
| Swipe down from the clock | quick settings |
| Middle button | the clock, from anywhere |
| Hold the left button | restart or turn off |

## Try it

**On your computer, without the board.** The simulator is the same firmware, with made-up devices. It runs on Windows and macOS; Linux is mostly
untested.

```bash
git clone https://github.com/Vancete/HOM32.git && cd HOM32
bin/hom32 doctor              # says what is missing, and how to install it
bin/hom32 sim                 # the hub in a window: the mouse is your finger
bin/hom32 dev zb add bulb     # from another terminal: a bulb that wants to join
```

**On the board**, connected over USB, with ESP-IDF 5.5.2 installed:

```bash
bin/hom32-board flash         # builds the firmware and puts it on the board
bin/hom32-board wifi          # joins your Wi-Fi (or do it on the screen)
```

On Windows, write `bin\hom32` and `bin\hom32-board`. The first flash replaces the board's factory firmware;
[docs/recovery.md](docs/recovery.md) says how to keep a copy. [Getting started](docs/getting-started.md) goes step by step.

## Built on figOS

HOM32 is made from [figOS](https://github.com/lcoutodemos/figOS), an operating system for small touch screens that looks and moves like Wear OS,
by the figOS authors. From it come the base of the system, most of the components on the screen and the simulator. HOM32's own are the Zigbee
hub, the version for the ESP32-C6, the clock, the history, the weather, HOM32.link and the two languages.

HOM32 is a modified version with a name of its own: the figOS project didn't make it and doesn't endorse it.

## To know more

- [Getting started](docs/getting-started.md), [drivers](docs/drivers.md), [recovery](docs/recovery.md) and [known issues](docs/known-issues.md).
- [How the hub works](design/os/hub.md), and [the rest of the design notes](design/README.md): the board, the weather, HOM32.link, Thread.
- [AGENTS.md](AGENTS.md): how the code is laid out and its rules, for people and coding agents. [CONTRIBUTING.md](CONTRIBUTING.md) and
  [SECURITY.md](SECURITY.md).

## Licence and credits

The code is under the [Apache License 2.0](LICENSE). [NOTICE](NOTICE) lists the third-party work in it, and [TRADEMARKS.md](TRADEMARKS.md) the names it uses.

- [figOS](https://github.com/lcoutodemos/figOS), by the figOS authors, Apache License 2.0.
- ESP-IDF and the Zigbee library (`esp-zigbee-lib`), by Espressif, Apache License 2.0: downloaded when the firmware is built.
- Google Sans Flex, by Google, and Mona Sans and Monaspace Neon, by GitHub, SIL Open Font License 1.1.
- Material Symbols icons, by Google, and motion modelled on Jetpack Compose and Android, by The Android Open Source Project, Apache License 2.0.
- stb_truetype, by Sean Barrett, public domain or MIT. cJSON, by Dave Gamble and contributors, MIT.
- Weather data by [Open-Meteo.com](https://open-meteo.com/), CC BY 4.0, free for non-commercial use, with cities from [GeoNames](https://www.geonames.org/).

This project is not affiliated with, endorsed by or sponsored by Google, Espressif, Waveshare, Sonoff, Tuya or the Connectivity Standards Alliance. Their
names are used only to say what this runs on, works with or is modelled on. HOM32 is not a certified Zigbee product.
