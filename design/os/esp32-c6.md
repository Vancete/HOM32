# figOS on the Waveshare ESP32-C6-Touch-AMOLED-2.16

Status: runs on the board and in the simulator (`--profile waveshare-c6-amoled-2.16`). It is figOS's first board with no
PSRAM, its first with a square glass and its first that isn't an ESP32-S3. It is meant to become a small home controller
(Zigbee, Thread, Matter); what is there for that so far is in "The home controller" below.

## The board

An ESP32-C6: one RISC-V core at 160 MHz, no FPU, 512 KB of RAM and nothing beside it, 16 MB of flash, Wi-Fi 6 on 2.4 GHz,
BLE 5 and an IEEE 802.15.4 radio. The pins are in the header of `core/board_ws_c6_216.c`; the constants and what was
checked are in `tools/figos/profiles/waveshare-c6-amoled-2.16.json` (`make test` compares the two).

| Part | figOS uses it for | Checked on the board (2026-12-24) |
| --- | --- | --- |
| CO5300 AMOLED, 480 × 480, corners about 64 px | everything; QSPI at 80 MHz, RGB888 | pictures, from what was sent to it; the corner's radius was not measured on the glass |
| CST9217 touch | as on the 1.75C | the chip answers; no finger has touched it yet |
| AXP2101 | battery, power off, the panel's and the codecs' supplies | reads the USB supply; no battery was fitted |
| PCF85063 clock | keeps the time with the power off (its own supply is the battery's) | the time came back after a restart |
| QMI8658 | Level, Tilt Maze, Orbit | z reads right lying on a desk; x and y come from Waveshare's drawing |
| ES8311, ES7210, two mics, speaker | sounds, Notes | a tone played by one was heard by the other |
| microSD slot | Files (`fig_files.h`) | no card was in it |
| PWR, BOOT and a third button | top, bottom and side (`FIG_HW_SIDE_BUTTON`) | through the console, not by hand |
| 802.15.4 radio | Home's scan (`fig_radio.h`) | found two Zigbee and two Thread networks |
| Wi-Fi | setup, Weather, Link | a scan finds networks and the setup hotspot comes up; the board has joined none yet, so nothing over TLS and no Link session has been tried on it |

The panel's tearing line only reaches a test point, so frames go out when they're ready. The card shares the panel's SPI
bus: a request to it waits its turn between two bands.

## Build, flash, simulate

```bash
bin/figos-board flash                                     # tells the C6 from the S3 boards by its chip
FIGOS_BOARD=waveshare-c6-amoled-2.16 idf.py -B build-waveshare-c6-amoled build      # by hand
bin/figos sim home tour --profile waveshare-c6-amoled-2.16
bin/figos check NAME --quick --profile waveshare-c6-amoled-2.16
```

`make test BOARD=waveshare-c6-amoled-2.16` in `tools/host` runs figOS's scenarios on it, and this board's own
(`scenarios-480/`). `bin/figos-board coredump` decodes a crash with ESP-IDF's RISC-V debugger; `bin/figos doctor --board`
says when it isn't installed.

`flash` refuses a firmware built for another chip. The firmware has its own sdkconfig (`sdkconfig.defaults.c6-amoled-2.16`),
partition table (`partitions-c6-16mb.csv`) and component lock (`dependencies.lock.esp32c6`).

The simulator builds the board's own renderer in `tools/host/build-c6`, with one memory pool of the size the board has
free: an app that asks for too much gets NULL there too. Its pictures are the RGB888 the panel is sent; the board's own
`shot` comes over the cable in RGB565.

## Drawing without a frame buffer (`GFX_BANDS`)

A frame of 480 × 480 RGB888 is 691 KB, more than the chip has. So `gfx_bands.c` keeps no frame:

1. The drawing calls (`shapes.c`, `text.c`, `icons.c`) each record an operation, a function and its arguments with the
   box it draws in, in a list of at most 20 KB (`dl.h`). It takes 1.2–1.6 ms.
2. At `gfx_end` the list is compared with the last frame's. Equal: nothing is drawn or sent. Else the boxes of what
   differs become at most eight rectangles.
3. Each rectangle is drawn a band at a time by running the operations that touch it, into one of two 23 KB buffers, while
   the other goes to the panel by DMA. What a later solid operation covers isn't drawn.

Nothing in the toolkit or in an app changes. A draw function must depend only on state, as it already had to: an operation
whose pointer leads to memory that changes needs a salt (`dl_salt`), or the comparison won't see it.

- **Letters and icons** can't be cached in RAM and take milliseconds to rasterise without an FPU. Each is rasterised once
  into the `glyphs` partition and read back through the flash cache (`glyphs.c`). `tools/board/make-glyphs.py` fills it
  beforehand with every one the simulator's scenarios draw, so a new board has nothing to rasterise. After changing a font,
  an icon or a type role:

  ```bash
  make -C tools/host BOARD=waveshare-c6-amoled-2.16
  python3 tools/board/make-glyphs.py tools/host/build-c6/figos-host glyphs.bin
  esptool.py --chip esp32c6 -p PORT write_flash 0xa60000 glyphs.bin
  ```

  Without it the board still works; each new letter then costs some milliseconds the first time it shows.
- **Circles, cards and arcs** are worked out in whole numbers and blended four pixels at a time (`shapes.c`). Their pixels
  match the floating-point ones within a level.
- **The console** says where the time goes: `gfxprof` lists each kind of operation since the last one, and the log every
  5 s says how many frames were drawn, how long each took and how much of it was sent.

Measured on the board, 2026-12-24:

| | Drawn and sent |
| --- | --- |
| A still screen | nothing; recording and comparing take 1.5 ms of each 20 ms loop |
| Tilt Maze's ball, Orbit (a moving box) | 52 frames a second, 2 ms each |
| A whole screen that changes (a push, a page) | 20–40 ms: 25–35 frames a second |
| The launcher dragged (six coloured icons scaled) | about 30 ms: 28–30 frames a second |
| The Timer's pages dragged (two pages at once) | 33 ms on average, 48 ms at most: 19–30 frames a second |

`fig_color_t` and the API are as on the other boards, and so are the 466 reference coordinates.

## The square glass (`FIG_GLASS_CORNER`)

What runs along the rim (TimeText, the top bar and its blind, the scroll and page indicators, rings at the edge, the
EdgeButton, lists' shrinking rows) asks `ui/glass.c` where the rim is (`fig_rim_at`, `fig_glass_half` …). With
`FIG_GLASS_CORNER` it is a rounded square's; without it, the circle's own maths as before. Dials keep their circle, in the
middle of the glass.

## Memory

On the board, 2026-12-24, with Wi-Fi's driver running and no network joined (no password was given to it):

| | KB |
| --- | --- |
| Static data and code in RAM | 114 of 442 |
| Free on the face after a start | 179 (the largest block 168) |
| … after Home, Orbit and Settings were opened | 156 |
| With the setup hotspot on (Settings › Wi-Fi › Use your phone) | 114 |
| An 802.15.4 scan with Home open, at its lowest | 121 |
| The drawing: two bands, two lists, the clips | about 90 |

`core/nopsram.h` is read before every figOS file on this chip: a buffer asked for in PSRAM comes from the one memory there
is, and `FIG_NO_PSRAM` says so where a size depends on it. What was too big was moved or is made when it is used:

- **A recording** (960 KB for 30 s) goes to the `rec` partition as it is made (`core/voice_flash.c`) and is read in place.
  Notes encodes it from there straight into Link's store (`fig_link_send_t.read`).
- **Pictures of a screen** (a push's snapshot) don't exist: both screens are drawn.
- The themes, Link's task and store, Tilt Maze's maze, Controller's deck and Files' folders exist while they're used.
- `heapwho` on the console of a build made with `FIGOS_HEAPWHO=1` lists who holds each block.

An app here should ask for what it needs when it opens and free it when its screen has left the stack (`apps/files`), and
size a buffer by its content.

## What this board doesn't have

- **Installed apps (WebAssembly).** The runtime and an app's 64 KB don't fit beside the drawing. `figos install` says so.
- **Lamp** (no LEDs). **Automatic translucent overlays over live content** work, but cost a whole redraw a frame.
- The panel shadow of `bin/figos-board stale` and the board's `film`: there is no copy of what was sent. `shot` draws the
  frame's list again.

## Flash

`partitions-c6-16mb.csv`: two firmware slots of 5 MB (the firmware takes 4 MB), the core dump, `glyphs` 2 MB, `rec`
1.9 MB, the apps' store, Link's store, and what the home controller will need: `zb_storage` and `zb_fct` (Zigbee's network
and factory data, the names Espressif's Zigbee library looks for), `fctry` (Matter's factory data) and `home` (128 KB for
devices, rooms and scenes). They are there now so that adding them later doesn't move anything.

## The home controller

What exists:

- **`fig_things.h`**: one list of the home's things (lights, plugs, blinds, thermostats, sensors) for every app, and a
  driver interface: a driver reports things and what they say, and carries out what is asked of them. An app never knows
  which protocol a thing speaks. The user's names and rooms are kept by the OS.
- **`fig_radio.h`**: a scan of the sixteen 802.15.4 channels: how loud each is, which Zigbee and Thread networks are in
  reach, which channel is the best for one of its own.
- **Home** (`apps/home`): the things by room, each with its page and its control, and the radio's page. With no driver it
  says that there are no devices yet; Settings in its top bar's blind turns on a set of made-up ones, a driver to copy. The side button opens it.
- **The clock**: automations at a time of day need one that a power cut doesn't clear.

What is missing, in the order that makes sense:

1. **A Zigbee coordinator** as a `fig_things` driver, on Espressif's `esp-zigbee-lib`. Its size was not measured here.
   There are 1.1 MB of flash left in a firmware slot, and what RAM the table above leaves free.
2. **Thread** (OpenThread, in ESP-IDF). As a border router the board has one radio for Wi-Fi and Thread, so each has a
   part of the time.
3. **Matter.** A controller keeps certificates and a session for each device, on top of Wi-Fi and Thread. Whether that fits
   in this chip's RAM was not measured, and it is doubtful. The plan that surely fits is a panel: the controller somewhere
   else in the house (Home Assistant, over its HTTP API) behind the same driver interface.

Wi-Fi and 802.15.4 take turns on the antenna (`esp_coex`). Here only the scan was tested, with no Wi-Fi network joined.
