# Device files: a Zigbee device that strays from the standard, described in a text file

Status: a proposal, nothing built. [hub.md](hub.md) has how the hub's Zigbee side works today.

## The problem

`hub/zigbee.c` knows a device by the standard's clusters. Most sensors, lights and plugs need nothing else. Three groups do:

| Strays how | Example | Today |
| --- | --- | --- |
| Says a standard value in its own scale, or claims a cluster it doesn't use | a plug whose watts are ten times too many and that doesn't say what to divide them by | shows a wrong value |
| Keeps a value in a cluster or attribute of its maker's | a battery in a maker's own record (Aqara's is in the code) | doesn't show it |
| Speaks Tuya's own protocol: one cluster, 0xEF00, with numbered data points | many cheap radiator valves, blinds, presence and air sensors (model `TS0601`) | paired, shown as "Other", nothing works |

Each now takes a change in the code and a new firmware. A file could say it instead.

## The file

Plain text, one fact a line, `#` comments. It is data, not a program: nothing in it runs.

```text
# a plug that says tenths of a watt
model TS011F
maker _TZ3008_reatplte
power scale 0.1
```

```text
# a radiator valve on Tuya's data points
model TS0601
maker _TZE200_example
kind thermostat
dp 2  target       scale 0.1  write
dp 3  temperature  scale 0.1
dp 13 battery
```

| Line | Says |
| --- | --- |
| `model WORDS`, `maker WORDS` | whom it is for, as the device names itself; the pairing page and the console's `zb` show both. `maker` may be left out |
| `kind KIND` | what to show it as: a light, plug, blinds, thermostat, climate, motion, door, leak, smoke |
| `VALUE scale N`, `VALUE invert`, `VALUE off` | a standard value corrected, turned round, or not shown |
| `attr CLUSTER ATTRIBUTE [maker CODE] VALUE [scale N] [write]` | a value kept somewhere else |
| `dp NUMBER VALUE [scale N] [invert] [write]` | a Tuya data point; `write`: the hub may set it |
| `on-join write CLUSTER ATTRIBUTE TYPE N` | something the device must be told once, when it joins |

`VALUE` is one the hub already has (`FIG_THING_*`: on, level, warmth, position, target, temperature, humidity, power, battery,
active). A file can't add a new kind of value, a screen, or a conversation with several steps: that stays in the code.

## Where it lives

1. The file is copied to the memory card, in `devices/`, from a computer.
2. Settings › Memory card › Device files lists them. A tap reads one, checks it and says what it is for, or the line that is
   wrong.
3. It is copied into the store on flash (`fig_store.h`, a value is 3,968 bytes at most). The card can then be taken out.
4. Devices of that model take it at once, and when they join. Removing it brings the standard back.

## Rules it has to keep

- A file comes from anybody: every number has its limits, a line that isn't understood refuses the whole file, and one file
  is at most 3 KB. It touches only devices of its own model.
- It can't reach the network's key, the Wi-Fi password or other devices.
- What comes over the radio stays untrusted: a data point's length is checked in the code, whatever the file says.

## What it takes

- `zigbee.c`: `VALUES[]` and `slot_from()` are tables already; a file adds rows for one device. New code: Tuya's 0xEF00
  frames (report, set, and the time they ask for), the file's reader, and the page in Settings.
- On the computer: `bin/hom32` checks a file, and the simulator plays a device with it, before it goes near the board.
- The files of other systems can't be read as they are: Zigbee2MQTT's and ZHA's are programs (JavaScript, Python). Their
  tables of data points say what to write in ours.

## In which order

1. The reader, `scale`, `invert`, `off`, `kind`, and the page: enough for the plug above, and it can be tried on a real one.
2. Tuya's data points: the most devices gained. A real one is needed to finish it: their firmware differs from maker to maker.
3. `attr` and `on-join`, when a device asks for them.
