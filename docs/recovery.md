# Recovery

What the hub does when its own code or the system's fails, and what you can do from the device and from a computer.

## What the device does on its own

Every boot records why the last one ended (a power-on, a restart, a crash, a watchdog). The board's log shows it as
`recovery: boot: <why>`, and `bin/figos-board log` prints the log.

- **The hub blamed for a crash.** The system tells its own crashes from those inside the hub's code. A panic is blamed only
  when the core dump is whole, is this firmware's, and shows the frame loop crashed.
- **Turned off.** Blamed twice without an hour of uptime in between, the hub is left out at the next start: the face and
  Settings work, and there are no devices on screen. Turn it back on in Settings › System, or from the safe-mode screen; it
  starts after a restart. The network and its devices are kept.
- **Safe mode** after four faulty boots in a row (the count is cleared by a minute of uptime). Only the system starts:
  no devices, no Zigbee, no Wi-Fi. The screen says why and offers Restart (start normally), the hub if it was turned off,
  and the resets below.
- **Unreadable settings** also start safe mode. The settings partition is left as it is; only a factory reset erases
  it.

## Starting safe mode by hand

- **The bottom button five times within 3 seconds**, in the first 10 seconds after boot. It is the
  button marked BOOT. After a boot that ended in a fault the system waits 2 seconds before it starts the hub, so there is
  time for this.
- **Settings › System › Restart in safe mode.**
- **The console**: `safe` (over USB: `bin/figos dev --target board console safe`).

To leave safe mode: Restart on the safe-mode screen, or Leave safe mode in the power menu (hold the bottom button).

## Resets

In Settings › System, and on the safe-mode screen:

| Reset | What is erased | What stays |
| --- | --- | --- |
| Reset network | the saved Wi-Fi networks | the Zigbee network and its devices |
| Reset app data | the devices as the hub knows them, their names and rooms, its settings | Wi-Fi, the device's own settings |
| Factory reset (asked twice) | everything: settings, Wi-Fi, the Zigbee network and its keys, the devices | the firmware |

To forget only the Zigbee network: Settings › Zigbee › Start over. After any of the last two every device has to be reset and
paired again.

Each reset is written to a journal first and runs after a restart. If the power is cut or it fails part way, the next
boot goes to safe mode, which offers "Try the reset again" (it continues where it stopped) or "Cancel the reset".

The console has the same resets: `reset network`, `reset appdata`, `reset factory`.

## Holding the top button

On the Waveshare boards, **holding the top button for 10 seconds always turns the board off**. The power chip (AXP2101)
does it, whatever the firmware is doing. The CrowPanel has no power chip and no off switch; unplug it.

## Over USB

A board that seems silent is usually still running: the USB serial link stops answering while the firmware runs. The
serial reader resets the USB link by itself when a command goes unanswered for 4 seconds. Only macOS has this
automatic reset; on Linux and Windows the reader keeps waiting. By hand:

```bash
bin/figos-board recover
```

On macOS this resets the USB link from the computer, and the firmware keeps running. If that does not bring the
board back, or on Linux and Windows, it reaches the chip's ROM loader over USB and restarts the chip. No button needs
to be held.

**Reflash.** `bin/figos-board flash` (with `--board crowpanel-1.28` for the CrowPanel, `--board waveshare-c6-amoled-2.16` for the ESP32-C6) reaches a board whose firmware
crashes or loops at boot: it tries the classic reset and then the USB unit's own reset, four rounds, waiting up to 20
seconds for the port after each. A build that failed is never flashed. A flash that was cut leaves "No bootable app
partitions" in the log: flash again. Flashing keeps settings and data.

The first flash of figOS replaces the board's factory firmware, and nothing in figOS can bring it back. To keep it,
read the whole flash into a file before that first flash, from ESP-IDF's environment:
`esptool.py --chip esp32c6 -p PORT read_flash 0 ALL backup.bin`. `esptool.py --chip esp32c6 -p PORT write_flash 0
backup.bin` writes it back.

**Erase everything** over USB, settings included, then flash:

```bash
. ~/esp/esp-idf/export.sh
esptool.py --chip esp32c6 -p PORT erase_flash
bin/figos-board flash
```

The web flasher's "Factory erase" does the same from a browser (not yet tested against a board).

## Crash reports

```bash
bin/figos-board log 200          # the board's recent log
bin/figos-board coredump         # the last core dump, decoded with the ELF that was flashed
```

The console also has `boot` (the boot record), `logs [N]` (the redacted log ring), `coredump info|erase`, and test
commands that cause each kind of failure: `crash panic`, `crash boot`, `crash app ID [hang] [start]`.
