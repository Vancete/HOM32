# Security

## Reporting a vulnerability

Use GitHub's private vulnerability reporting on this repository: the **Security** tab, then **Report a
vulnerability**. Please don't open a public issue or pull request for a security problem.

Include what is affected (the firmware version from Settings › About or `bin/hom32-board version`, the board), how to reproduce it, and what an attacker can do with it. You will get an answer in the report's
thread.

## Scope

- **Zigbee** (`components/figos/hub/zigbee.c`, `zb_port.c`): a frame from a radio within reach that makes the hub crash, write
  outside its buffers, or do something nobody asked for; letting a device join while the pairing page isn't showing; the
  network's key given away.
- **The rest of the firmware** (`components/figos/`, `main/`): anything that lets another device on the network, a computer on
  USB, or a web page run code, read data or change settings it shouldn't. That includes Improv Wi-Fi, the serial console, the
  HTTPS client, the store and the recovery system.
- **HOM32.link** (`components/figos/hub/link.c`, and its web page, a project of its own): reading what is in somebody else's panel and isn't shared with you, changing or deleting it, or a hub writing outside
  its own document. Its limits are in [design/os/link.md](design/os/link.md#how-the-hub-signs-in).
- **The web flasher** (`web/`).

## Not in scope

- Physical access to the board. Firmware and data are not encrypted: whoever holds it, or its USB cable, can read the Wi-Fi
  password and the Zigbee network's key.
- A radio that listens in the minutes a new device joins. Zigbee gives it the network's key under a well-known one unless
  install codes are used, which the hub doesn't do yet (design/os/hub.md).
- Bugs in ESP-IDF, esp-zigbee-lib or other third-party code that is not changed here: report them to their projects. Tell us
  too if the hub is affected.
