# Design notes

What this firmware is now, and why:

- [os/hub.md](os/hub.md): HOM32, the home hub, its screens and its Zigbee side.
- [os/device-files.md](os/device-files.md): drivers: devices that stray from the standard, described in a file; how it works inside.
- [os/thread.md](os/thread.md): a review: Thread on this hub.
- [os/weather.md](os/weather.md): the weather: how it is asked for, and why Open-Meteo.
- [os/link.md](os/link.md): HOM32.link: the home on a web page, how a hub signs in, what is sent.
- [os/esp32-c6.md](os/esp32-c6.md): the board it is made for, drawing without a frame buffer, memory, flash.
- [os/wifi-setup.md](os/wifi-setup.md): joining a Wi-Fi network.

The others came with figOS, the small-screen OS under the hub. What they say of the toolkit, the renderer, power, the
clock, the store and recovery still holds. They also name things that are no longer in this repository: the launcher, the
apps (Timer, Notes, Controller, Level, Weather …), apps installed as WebAssembly, the hotspot for a phone, and figOS Link
(a protocol to a computer). Read those parts as history, and the numbers measured with them too.

- os/: `foundation.md` (flash, partitions, recovery, the store), `multi-size.md`, `performance.md`, `power.md`,
  `time-setting.md`, `face-model.md`, `leds.md`, `crowpanel.md`, `device-capture.md`.
- round-shell/: `nav-model.md`, `top-bar-pattern.md`, `slider.md`, `circular/`, `wear-m3-spec.md`, `icons/`.
