# Getting started

This page covers the tools to install, the simulator, flashing each board, Wi-Fi and the time. Run every command from
the repository's root. On Windows, write `bin\hom32` and `bin\hom32-board` (the `.cmd` launchers next to the scripts).

## 1. Check the computer

```bash
bin/hom32 doctor
```

`doctor` checks the simulator's tools and the board's tools separately, and prints the exact command for each thing
that is missing. The simulator needs no ESP-IDF: without it, doctor says the simulator is ready and exits 0.
`bin/hom32 doctor --board` also exits 1 until the board's tools are ready. Its output on a computer with everything
installed and two boards plugged in:

```
Simulator: the simulator and the tests (bin/hom32 sim, check)
  ok    Python          3.14.5
  ok    clang, make     /usr/bin/clang
  ok    sdl2-config     /opt/homebrew/bin/sdl2-config
  ...
Board: building for a board and flashing it (ESP-IDF)
  ok    ESP-IDF         5.5.2
  ok    esptool         esptool.py v4.12.0
  need  Board           several boards on USB: /dev/cu.usbmodem101, /dev/cu.usbmodem1101; choose one with --port PORT or FIGOS_PORT=PORT
The simulator is ready: bin/hom32 sim
```

## 2. Install the prerequisites

### macOS

- The simulator: `xcode-select --install` (clang, make, zlib, git), Python 3.9 or newer, then
  `brew install sdl2 ffmpeg resvg`. SDL2 is for the window (without it the simulator runs headless), ffmpeg for GIFs
  and films, resvg for the hub's own icons.
- The board: ESP-IDF 5.5.2 in `~/esp/esp-idf` (or set `IDF_PATH`), with Espressif's macOS prerequisites:

  ```bash
  git clone -b v5.5.2 --recursive --depth 1 --shallow-submodules https://github.com/espressif/esp-idf.git ~/esp/esp-idf
  ~/esp/esp-idf/install.sh esp32c6         # esp32c6,esp32s3 for figOS's S3 boards too
  ```

### Linux

The tools and `tools/host/Makefile` handle Linux, but Linux is **not yet tested** beyond one check: the host harness
builds with clang on Ubuntu 24.04 and runs a scenario headless. The window, `make test`, `hom32 check` and the films
are untested there.

| What | Debian, Ubuntu | Fedora | Arch |
| --- | --- | --- | --- |
| Needed: clang, make, zlib, xxd, Python, Git | `sudo apt install clang make zlib1g-dev xxd python3 git` | `sudo dnf install clang make zlib-devel vim-common python3 git` | `sudo pacman -S --needed clang make zlib vim python git` |
| The window (SDL2) | `libsdl2-dev` | `SDL2-devel` | `sdl2` |
| GIFs and films | `ffmpeg` | `ffmpeg-free` | `ffmpeg` |
| `hom32 sim --net` (libcurl) | `libcurl4-openssl-dev` | `libcurl-devel` | `curl` |
| Icons | `cargo install resvg` | `cargo install resvg` | `resvg` |

On older Debian and Ubuntu releases xxd is in `vim-common`. For the board: ESP-IDF 5.5.2 in `~/esp/esp-idf` with
Espressif's Linux prerequisites, then `install.sh esp32c6`, as on macOS. Your user needs the `dialout` group for
`/dev/ttyACM*` (on Arch, `uucp`); `bin/hom32 doctor` says so.

### Windows 10 and 11

From PowerShell or cmd:

- Python 3.9 or newer (`winget install -e --id Python.Python.3.13`) and Git (`winget install -e --id Git.Git`).
- ESP-IDF 5.5.2, from a plain PowerShell window (its installer refuses MSYS and Git Bash):

  ```powershell
  git clone -b v5.5.2 --recursive --depth 1 --shallow-submodules https://github.com/espressif/esp-idf.git $HOME\esp\esp-idf
  $HOME\esp\esp-idf\install.ps1 esp32c6
  ```

- The simulator and tests build with MSYS2's clang: `winget install -e --id MSYS2.MSYS2`, then

  ```powershell
  C:\msys64\usr\bin\pacman -S --needed make vim mingw-w64-clang-x86_64-clang mingw-w64-clang-x86_64-SDL2 mingw-w64-clang-x86_64-zlib mingw-w64-clang-x86_64-curl mingw-w64-clang-x86_64-ffmpeg mingw-w64-clang-x86_64-resvg
  ```

  `bin\hom32` runs make in MSYS2 itself (set `MSYS2_ROOT` if it isn't `C:\msys64`).
- The board is a COM port (`bin\hom32-board ports` lists it). Windows 10 and 11 need no driver.

On Windows the simulator does not check task stacks.

On every computer, the frame budgets `smooth` and `no stalls` scale the computer's drawing time by one factor
(`draw_scale`), fitted on the maintainers' 14-inch MacBook Pro. A slower or busy computer can miss them with
correct code, so `bin/hom32 check` prints them as warnings (`FIGOS_HOST_TIMING=strict` fails). The board is the real judge of
speed.

## 3. Run the simulator

```bash
bin/hom32 sim                                 # the hub in a window (the ESP32-C6's 480 × 480 glass)
bin/hom32 sim h1-devices                      # a scripted run, headless: pairing, rooms, each kind's control
bin/hom32 sim --profile crowpanel-1.28        # another board's build (240 × 240, a knob, no radio for devices)
```

In the window the mouse is the finger, Up and Down are the two buttons, P takes a screenshot, R records, and Esc quits.
Its Zigbee devices are made up. From another terminal, while it runs:

```bash
bin/hom32 dev zb add bulb                     # a bulb that wants to join: Home › Add device finds it
bin/hom32 dev zb add climate kitchen          # also: white plug strip blinds trv door motion leak smoke
bin/hom32 dev zb say kitchen temp 23.4        # what it measures now
bin/hom32 dev shot now                        # prints the PNG's path
```

A scripted run prints the paths of everything it wrote: the shots, a contact sheet, films, a GIF and an MP4, and the
cost model's report. Open `contact.png` to see every shot on one sheet. `bin/hom32 sim --headless &` runs it with no window.

## 4. Flash a board

Plug the board in over USB-C. `bin/hom32-board flash` builds the firmware and flashes it. It reads the chip's kind
and flash size first (an ESP32-C6 is the Waveshare C6 2.16; an ESP32-S3 with 32 MB the Waveshare 1.75C, with 16 MB the
CrowPanel), builds for that board in its own folder (`build/`, `build-crowpanel/` or `build-waveshare-c6-amoled/`), and
refuses to write a build made for another board or a chip too small for it. It exits
nonzero on any failure. No button needs to be held.

Flashing HOM32 replaces the board's factory firmware. The first time, `flash` prints the chip, its flash size, the board
it will flash as and what it overwrites, and asks you to type `yes` (`--yes` skips the question). To keep the factory
firmware, read the whole flash into a file first, from ESP-IDF's environment (`. ~/esp/esp-idf/export.sh`); a 32 MB
chip takes several minutes (`--chip esp32s3` for the S3 boards):

```bash
esptool.py --chip esp32c6 -p PORT read_flash 0 ALL backup.bin    # later: esptool.py --chip esp32c6 -p PORT write_flash 0 backup.bin
```

**A LiPo battery:** both Waveshare boards have a battery connector. Charging was not checked with a battery fitted, and
it has no low-battery cutoff: it doesn't turn the board off when the battery runs low. Don't leave a board with a
battery charging unattended, and unplug the battery when you store the board.

With one board on USB, it is found. With several, the tools stop and ask; list the ports and name one:

```bash
bin/hom32-board ports
FIGOS_PORT=/dev/cu.usbmodem101 bin/hom32-board flash      # or --port PORT
```

### Waveshare ESP32-C6-Touch-AMOLED-2.16 (the hub's board)

```bash
bin/hom32-board flash
```

By hand: `FIGOS_BOARD=waveshare-c6-amoled-2.16 idf.py -B build-waveshare-c6-amoled build`, then
`idf.py -B build-waveshare-c6-amoled -p PORT flash`. In PowerShell set `$env:FIGOS_BOARD = "waveshare-c6-amoled-2.16"`
first.

PWR is the middle one of the three buttons, BOOT the left one. As they come the left one shows the notifications, the middle one the
clock and the right one the devices as cards; Settings › Buttons changes that. The first time a letter
or an icon shows it is made and kept in flash, so the first minutes are a little slower;
[design/os/esp32-c6.md](../design/os/esp32-c6.md) says how to fill that store beforehand.

### figOS's two ESP32-S3 boards

They build and start, but have no 802.15.4 radio: the hub says so and has no devices.

```bash
bin/hom32-board flash --board waveshare-amoled-1.75c      # by hand: idf.py build
bin/hom32-board flash --board crowpanel-1.28              # by hand: FIGOS_BOARD=crowpanel-1.28 idf.py -B build-crowpanel build
```

### Without a build

No prebuilt release is published yet, so flashing needs a build of your own. Build once (`bin/hom32-board flash` or
`idf.py build`, above). Then, in ESP-IDF's environment, write the merged image and make a release folder from the build:

```bash
idf.py merge-bin                                               # build/merged-binary.bin: every image in one file
python3 tools/board/make-release.py --build build --out dist   # dist/figos-VERSION-BOARD/: the images, manifest.json, SHA256SUMS
```

`make-release.py` copies `build/merged-binary.bin` into the folder and stops with an error when the file is missing.
For another board add its folder and name: `--build build-waveshare-c6-amoled --board waveshare-c6-amoled-2.16`.

That folder can then be flashed on a computer without ESP-IDF. `web/` is a web flasher for it, from Chrome or Edge, and
`web/README.md` has the same steps with `esptool.py` alone. The web flasher has not been tested against a board yet.

### After flashing

```bash
bin/hom32-board version          # the firmware's version and commit
bin/hom32-board log 40           # the board's last log lines
bin/hom32-board shot out.png     # what was sent to the panel, as a PNG
```

These go through a serial reader (`bin/hom32-board serial`, started on demand) that owns the board's USB serial port
while it runs. Its files are in `~/.hom32/board` (`FIGOS_BOARD_DIR` changes it).

## 5. Wi-Fi

Wi-Fi gives the device the time and, if you ask for them, a city's weather and your devices on the web ([HOM32.link](../design/os/link.md)). Zigbee needs none of it. The device keeps up to four networks, and saves one only after it
has joined it.

1. **On the device:** Settings › Wi-Fi, tap a network and type its password.
2. **From the command line, over USB:** `bin/hom32-board wifi` asks for the network's name (offering the computer's current
   one when it can read it) and its password, which is typed in the terminal and not shown.
3. **From the web flasher**, after an install or with "Connect for Wi-Fi" (Improv Wi-Fi over the same cable). Not yet tested
   against a board.

## 6. The time

The ESP32-C6 board has a clock that keeps the time while it has power or a battery. The S3 boards don't. Until the device
knows the time, the watch face says "Time not set". It gets it in three ways:

- **Wi-Fi:** from SNTP (`pool.ntp.org`, `time.apple.com`) once the device is on a network.
- **USB:** the serial reader (`bin/hom32-board serial`, which the other `hom32-board` commands start) sends the
  computer's time and time zone when it connects and at each boot of the board.
- **By hand:** Settings › Date & time, on the device.

The time zone is UTC until one is chosen in Settings › Date & time.

## 7. The first device

1. On the hub: swipe up from the clock, then Add device. The first time it listens for a quiet channel and makes the network,
   which takes some seconds.
2. Put the device in pairing mode, close to the hub: usually its button held for five seconds, or a bulb turned off and on
   several times. Its own instructions say.
3. It shows in the list as it is set up. Tap it to give it a name and a room.

The network lets devices in for three minutes, and only while that page shows.
