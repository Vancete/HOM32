# HOM32 on the Waveshare ESP32-C6-Touch-AMOLED-2.16

Status: runs on the board and in the simulator (`--profile waveshare-c6-amoled-2.16`, what `bin/hom32` uses unless told
otherwise). It is the home hub's board ([hub.md](hub.md)): figOS's first with no PSRAM, its first with a square glass and its
first that isn't an ESP32-S3.

## The board

An ESP32-C6: one RISC-V core at 160 MHz, no FPU, 512 KB of RAM and nothing beside it, 16 MB of flash, Wi-Fi 6 on 2.4 GHz,
BLE 5 and an IEEE 802.15.4 radio. The pins are in the header of `core/board_ws_c6_216.c`; the constants and what was
checked are in `tools/figos/profiles/waveshare-c6-amoled-2.16.json` (`make test` compares the two).

| Part | figOS uses it for | Checked on the board (2026-12-24) |
| --- | --- | --- |
| CO5300 AMOLED, 480 × 480, corners about 64 px | everything; QSPI at 80 MHz, RGB888 | pictures, from what was sent to it; the corner's radius was not measured on the glass |
| CST9217 touch | as on the 1.75C | a finger moved through the screens and typed a password (2026-12-25) |
| AXP2101 | battery, power off, the panel's and the codecs' supplies | reads the USB supply; says that no battery is fitted, in each of 256 readings over four hours (2026-12-26), and then none is shown; one was never fitted |
| PCF85063 clock | keeps the time with the power off (its own supply is the battery's) | the time came back after a restart |
| QMI8658 | nothing yet (`fig_imu.h` reads it) | z reads right lying on a desk; x and y come from Waveshare's drawing |
| ES8311, speaker | sounds, the water and smoke alarm | a tone played was heard by the board's own microphones, when the firmware still recorded |
| ES7210, two microphones | nothing: the hub records nothing, and the chip isn't started | |
| microSD slot | Settings › Memory card shows it (`fig_files.h`) | an 8 GB card mounted, its folder listed and its free space counted (2026-12-25); nothing written yet |
| PWR, BOOT and a third button | top, bottom and side (`FIG_HW_SIDE_BUTTON`) | pressed by hand: each is where Settings › Buttons says, left, middle and right (2026-12-26) |
| 802.15.4 radio | Zigbee, as the coordinator (`hub/zb_port.c`), and the scan that picks its channel | the scan found two Zigbee and two Thread networks; the hub formed its own on channel 16 and had it again after a restart; a thermometer paired (2026-12-25) |
| Wi-Fi | the time | a network joined with the password typed on the glass (2026-12-25) |

The card shares the panel's SPI bus: a request to it waits its turn between two bands.

### The panel's refresh

Movements show diagonal breaks on the glass (seen by its user, 2026-12-25), and **the cause isn't known**. Nothing tells when the
panel refreshes, so frames go out when they're ready:

- its tearing-effect line only reaches a test point;
- it doesn't answer reads. `03h` with a register's number was sent pin by pin, seen right on the pins, with the four data lines
  watched for 64 clocks: nothing drives them (Get Scan Line `45h`, the power mode, the identification).

**Tried, and no better by eye**: the glass is mounted turned (`36h` = `30h`), so by its datasheet it refreshes column by column
while its memory is written in our rows, which would break a movement along a diagonal. Frames were sent in columns 120 px wide
instead, from the left and from the right, beside the rows, over bars moving down the whole screen. The three looked the same, so
frames go out in rows, the simplest. (Columns were no faster: 18 ms a frame at 120 px and 19.5 at 32, against 17.5 in rows.)
What is left to try is a wire from the test point to a free pin, and waiting for it before each frame.

## Build, flash, simulate

```bash
bin/hom32-board flash                                     # tells the C6 from the S3 boards by its chip
FIGOS_BOARD=waveshare-c6-amoled-2.16 idf.py -B build-waveshare-c6-amoled build      # by hand
bin/hom32 sim                                             # a window
bin/hom32 sim h1-devices                                  # a scenario
bin/hom32 check --quick
```

`make test BOARD=waveshare-c6-amoled-2.16` in `tools/host` runs the system's scenarios on it, and this board's
own (`scenarios-480/`: the hub, the side button, the memory card). `bin/hom32-board coredump` decodes a crash with ESP-IDF's RISC-V debugger; `bin/hom32 doctor --board`
says when it isn't installed.

`flash` refuses a firmware built for another chip. The firmware has its own sdkconfig (`sdkconfig.defaults.c6-amoled-2.16`),
partition table (`partitions-c6-16mb.csv`) and component lock (`dependencies.lock.esp32c6`).

The simulator builds the board's own renderer in `tools/host/build-c6`, with one memory pool of the size the board has
free: what asks for too much gets NULL there too. Its pictures are the RGB888 the panel is sent; the board's own
`shot` comes over the cable in RGB565.

## Drawing without a frame buffer (`GFX_BANDS`)

A frame of 480 × 480 RGB888 is 691 KB, more than the chip has. So `gfx_bands.c` keeps no frame:

1. The drawing calls (`shapes.c`, `text.c`, `icons.c`) each record an operation, a function and its arguments with the
   box it draws in, in a list of at most 20 KB (`dl.h`). It takes 1.2–1.6 ms.
2. At `gfx_end` the list is compared with the last frame's. Equal: nothing is drawn or sent. Else the boxes of what
   differs become at most eight rectangles.
3. Each rectangle is drawn a band at a time by running the operations that touch it, into one of two 23 KB buffers, while
   the other goes to the panel by DMA. What a later solid operation covers isn't drawn.

Nothing in the toolkit or in a screen changes. A draw function must depend only on state, as it already had to: an operation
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
- **A chart's line** (thin, its points from left to right) is drawn by columns, also in whole numbers (`thin()` in `shapes.c`). As
  any other line, in floats, the four of the panel's cards took 70 ms of each frame, 83 % of the drawing. Any other line still
  is: a long one that moves is dear here.
- **The console** says where the time goes: `gfxprof` lists each kind of operation since the last one, and the log every
  5 s says how many frames were drawn, how long each took and how much of it was sent.

Measured on the board, 2026-12-24:

| | Drawn and sent |
| --- | --- |
| A still screen | nothing; recording and comparing take 1.5 ms of each 20 ms loop |
| A small moving part (a slider's edge, the loading indicator) | 52 frames a second, 2 ms each |
| A whole screen that changes (a push, a page) | 20–40 ms: 25–35 frames a second |
| The panel following a finger, four cards and their lines (2026-12-29) | 30 ms, the worst 37; it was 95 and 190 |

`fig_color_t` and the API are as on the other boards, and so are the 466 reference coordinates.

## The square glass (`FIG_GLASS_CORNER`)

What runs along the rim (TimeText, the top bar and its blind, the scroll and page indicators, rings at the edge, the
EdgeButton, lists' shrinking rows) asks `ui/glass.c` where the rim is (`fig_rim_at`, `fig_glass_half` …). With
`FIG_GLASS_CORNER` it is a rounded square's; without it, the circle's own maths as before. Dials keep their circle, in the
middle of the glass.

The EdgeButton is a bar there, 300 × 72 px (`FIG_EDGE_ACTION_H`): 112 px, as on the round glass, took a quarter of the height
for one word. What was laid out over it grew by those 40 px: the charts of a device's history and the brightness's curve, the
keyboard's keys (60 px tall, 56 before), safe mode's three power buttons (96, 76 before), and a list's last row now rests
24 px over the button, so three rows show with it instead of two. Its target is still 96 px (it reaches 18 px over the bar).

## Memory

On the board, 2026-12-24, with Wi-Fi's driver running, no network joined, and the Zigbee network up with no devices:

| | KB free |
| --- | --- |
| At the start of `app_main` | 367 |
| Before Wi-Fi starts | 276 |
| On the face, Wi-Fi's driver and Zigbee running | 157 (the largest block 148) |
| … on Wi-Fi's list and the keyboard | 134 |
| … at its lowest while those pages were opened | 109 |
| Without a Zigbee network (the stack isn't started) | about 206 on the face |
| The drawing: two bands, two lists, the clips (in the figures above) | about 90 |

A device takes a few hundred bytes, and the stack makes its own tables at its start, so a full home costs little more. That was
worked out from the code: the board has had no devices.

`core/nopsram.h` is read before every figOS file on this chip: a buffer asked for in PSRAM comes from the one memory there
is, and `FIG_NO_PSRAM` says so where a size depends on it. What was too big was moved or is made when it is used:

- **Pictures of a screen** (a push's snapshot) don't exist: both screens are drawn.
- The themes, the store's work and every page's rows exist while they're used.
- `heapwho` on the console of a build made with `FIGOS_HEAPWHO=1` lists who holds each block.
- **The HTTPS client** (`core/http.c`): its task and its slots are given back five seconds after the last answer (12 KB). A
  request takes some 45 KB while it lasts. The connection kept open for the web's orders (`fig_events_open`) takes 27 KB, only with Web control on.

A screen here asks for what it needs when it opens and frees it when it has left the stack (`hub_rows_sweep`), and sizes a
buffer by its content.

## What this board doesn't have

- A knob and lights. **Translucent layers over live content** work, but cost a whole redraw a frame.
- The panel shadow of `bin/hom32-board stale` and the board's `film`: there is no copy of what was sent. `shot` draws the
  frame's list again.

## Flash

`partitions-c6-16mb.csv`: two firmware slots of 5 MB (the firmware takes 3.7 MB), the core dump, `glyphs` 2 MB, the store
(`storage`: the devices, their drivers, what they measured), `zb_storage` (Zigbee's network and keys), and room for later: `spare` 1.9 MB
(it held Notes' recordings) and `fctry` for Matter's factory data. A new firmware keeps all of them; Settings › System ›
Factory reset erases them.
