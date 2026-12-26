# Drivers: how a file changes what the hub makes of a device

[docs/drivers.md](../../docs/drivers.md) is for whoever writes one: the lines, the values, how to install it. This is how it
works inside and why.

## Why files

`hub/zigbee.c` knows a device by the standard's clusters. Three groups need more: those that say a standard value in a scale
of their own, those that keep one in a cluster of their maker's, and those that speak Tuya's protocol (cluster 0xEF00, with
numbered data points). There are hundreds of the last, their numbers differ from model to model, and each took a change in the
code and a new firmware. A file says it instead.

It is data and not a program on purpose. A program would need an interpreter in RAM that isn't there, and could do anything;
a table of rules can be checked whole before any of it is used, and what it can break is one model of device. That is also why
the files of Zigbee2MQTT and ZHA can't be read as they are: they are JavaScript and Python.

## The pieces

| Piece | What |
| --- | --- |
| `hub/drivers_read.c` | the language: text in, a `drv_t` of rules out, or the line that is wrong and why |
| `hub/drivers.c` | those installed: kept as text in the store (`drv/NAME`), read once as the hub starts, found for a device by its model and maker; the console's `driver` |
| `hub/drivers_ui.c` | Settings › Zigbee › Drivers: those installed, those on the card |
| `hub/zigbee.c` | what the rules do |
| `bin/hom32 driver`, `bin/hom32-board driver` | the same reader on a computer; installing over USB |

**The text is kept, not the rules.** A later firmware that understands more, or lays its rules out another way, reads the same
text again. One it can't read any more is left out, with a line in the log.

**The device's own word stays as it was.** What is kept on flash of a device (`kept_t`) is what it said of itself. The driver is
laid over it when it is used: `kind_of()` and `fn_of()` in place of the slot's own, and `got()` for the values. So removing a
driver, or taking another, needs no new pairing.

| A rule from | Where it acts |
| --- | --- |
| a standard value (`power scale 0.1`) | `got()`, where every standard value enters, and `zb_set()` the other way round |
| `attr` | `heard_attr()`, before the standard's meaning; bound and read by the device's set-up steps |
| `dp` | `heard_tuya()`; set by `tuya_set()` |
| `on-join` | the set-up steps, once |

A value a driver brings, or ignores, is no longer taken from the standard.

**A driver installed after its device.** One with mains power is told and read at once. One on a battery sleeps: it is tried
when it next speaks, from the first step, up to three times. If the hub restarts before that, its values are read as always but
its `on-join` lines wait for the next pairing or for the driver to be installed again.

## Tuya's protocol, as far as it is spoken

A frame of cluster 0xEF00 carries a count of two bytes and then data points: number, type, length (two bytes, the highest
first), value. Commands understood from the device: 0x01 and 0x02 (values), 0x05 and 0x06 (values again), 0x24 (what time is
it?), 0x25 (is there a network?). Sent: 0x00 (set), 0x03 (say everything), and the answers to 0x24 and 0x25. The wire format
was checked against zigbee-herdsman's source. Booleans, enums, numbers and bitmaps are read; texts and raw records are only
shown by `driver watch`.

The time and the network are answered with no driver too: a valve's own display and programme are right without one.

## The rules it keeps

- A line that isn't understood refuses the whole file. Every number has its limits. `tools/host/src/fuzz.c` gives the reader
  100,000 files made of chance under AddressSanitizer in every `make test`.
- What comes over the radio stays untrusted, whatever the file says: a data point's length is checked before it is read, and
  values are held to their limits. `h4-chance.scn` sends Tuya frames made of chance to two devices with drivers.
- A file can't reach the network's key, the Wi-Fi password, another model's devices or the flash.
- RAM: some 300 bytes a driver and 24 a rule. The page holds its list only while it is open.

## What is left

- **No real Tuya device has been tried**, only made-up ones in the simulator (`h12-drivers.scn`). The first real one is the test.
- One thing for each driver: a four-gang switch on data points needs something like `thing 2` before some of its lines.
- Values inside raw records (energy meters): a rule with a place in the record.
- Seeing what a device says (`driver watch`) on the hub's own screen, for who has no computer at hand.
