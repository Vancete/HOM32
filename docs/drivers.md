# Drivers: a Zigbee device that strays from the standard

Most sensors, lights and plugs say what they are and need nothing. Some don't: a plug whose watts are ten times too many, a
battery kept where only its maker looks, a radiator valve that speaks Tuya's own protocol (model `TS0601`). A **driver** is a
text file, its name ending in `.hom`, that tells the hub how to read one of those. It is data, not a program: nothing in it runs, and it touches only the
devices of its own model.

```text
# a radiator valve on Tuya's data points
model TS0601
maker _TZE200_example
kind thermostat
dp 2  target       scale 0.1  write
dp 3  temperature  scale 0.1
dp 13 battery
```

## Installing one

- **From the memory card.** Copy the file into a folder called `drivers`, put the card in the hub,
  and open Settings › Zigbee › Drivers. Each file is read and checked there: a tap installs it, and one with a mistake says its
  line. The card can be taken out afterwards.
- **Over USB**, without taking the card out: `bin/hom32-board driver FILE`.

The devices it is for change at once, and new ones of that model find it when they are paired. A tap on an installed driver
removes it, and its devices go back to what they say of themselves. Twelve fit. One with the same file name takes the place of
the one before. Each device has at most one: a second driver for the same model and maker is refused.

`bin/hom32 driver FILE` checks a file on the computer with the hub's own reader. No board is needed.

## The lines

One fact a line. `#` begins a comment. Whole numbers may be written `513` or `0x0201`. A line that isn't understood refuses the
whole file. At most 3 KB and 24 lines about values.

| Line | Says |
| --- | --- |
| `model WORDS` | Whom it is for, exactly as the device names itself. Every driver has one |
| `maker WORDS` | … and of which maker. Up to eight lines; with none, any maker's. A driver that names the maker goes before one that doesn't |
| `kind KIND` | What to show it as: `light` `plug` `blinds` `thermostat` `climate` (thermometer) `motion` `door` `leak` `smoke`. Without it, what the device says, or what its values make of it |
| `VALUE scale N` | A standard value multiplied by N |
| `VALUE invert` | … turned round: open is closed, 30 % is 70 % |
| `VALUE ignore` | … not shown |
| `dp NUMBER VALUE …` | A Tuya data point that is one of the hub's values. After it, any of `scale N`, `invert`, `write` (the hub may set it), `enum` (when set, it's sent as Tuya's enum) |
| `attr CLUSTER ATTRIBUTE [maker CODE] VALUE …` | A value kept in another attribute. After it, any of `scale N`, `invert`, `write TYPE` |
| `on-join write CLUSTER ATTRIBUTE TYPE N [maker CODE]` | Something it must be told when it joins, or when its driver is installed. Up to six |
| `clock 2000` | Tuya devices that ask for the time get it counted from 1970; this one counts from 2000 (its clock shows the wrong year without it) |

`VALUE` is one the hub already has. A driver can't add a new kind of value or a screen.

| Value | In the file it is | `write` | `scale` | `invert` |
| --- | --- | --- | --- | --- |
| `on` | 0 or 1 | yes | | yes |
| `level`, `warmth`, `position` | 0 to 100 %; a position of 100 is open, a warmth of 100 the warmest | yes | yes | yes |
| `target` | °C | yes | yes | |
| `temperature`, `power` | °C, W | | yes | |
| `energy` | kWh in all: a meter's counter, which only grows | | yes | |
| `humidity`, `battery` | % | | yes | yes |
| `active` | 0 or 1: open, motion, water, smoke. Any number but 0 is 1 | | | yes |

`scale` is what the device's number is multiplied by: a dimmer that counts to 1000 is `scale 0.1`, a thermometer in tenths of a
degree `scale 0.1`. Tuya's plugs count hundredths of a kWh and don't say so: the hub takes it for granted, and one that counts thousandths is
`energy scale 0.001`. When the hub sets the value it divides by it. Decimals take a point.

`TYPE` is Zigbee's: `bool` `u8` `u16` `u32` `s8` `s16` `s32` `enum8` `enum16` `map8` `map16`.

## Writing one

1. **What it calls itself.** Its page in the hub shows its maker and model at the bottom. So does
   `bin/hom32 dev --target board console zb`, with the exact spelling.
2. **What it says.** `bin/hom32-board driver watch` prints everything every device says, as it says it:

   ```text
   2c12 dp 2 value = 210
   2c12 dp 13 value = 87
   3a01 endpoint 1 attr 0x0402 0x0000 = 2134
   ```

   Turn the knob, open the window, press the button, and see which number moves.
3. **Or what others found.** [Zigbee2MQTT](https://www.zigbee2mqtt.io/supported-devices/) and
   [ZHA](https://github.com/zigpy/zha-device-handlers) know hundreds of Tuya devices. Their files are programs and can't be
   used as they are, but their tables of data points say what to write here.
4. `bin/hom32 driver FILE`, then `bin/hom32-board driver FILE`, and look at the device.

[drivers/](drivers/) has examples. Those marked "not tried" have their numbers from those projects' tables: nobody has used them
with this hub yet.

## What a driver can't do

- A device with several things in one Tuya protocol (a four-gang switch): one driver makes one thing of it.
- Values inside a longer record (some Tuya energy meters pack volts, amps and watts into one data point).
- A conversation with several steps (locks, infrared remotes), or a week's programme.

How it works inside, and why it is like this: [design/os/device-files.md](../design/os/device-files.md).
