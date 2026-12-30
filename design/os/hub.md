# HOM32, the home hub

Status: runs on the board (Waveshare ESP32-C6-Touch-AMOLED-2.16) and in the simulator. On the board it has formed its
Zigbee network, paired **five real devices** (a Sonoff SNZB-02DR2 thermometer on 2026-12-25, ready six seconds after it joined, three more and a `TS011F` plug since) and
found them again after a restart. A device's value of now isn't kept on flash: after a restart the hub asks for it, one on a battery every 30 s for ten minutes at most
(the thermometer answered within 20 s), and until a device answers it says "Nothing heard yet". What
follows about other kinds was tested with made-up ones in the simulator, which send the bytes that real ones send.

## The screens

| Screen | What | File |
| --- | --- | --- |
| The start | HOM32 and a ring that turns, while Wi-Fi joins and brings the time: 2 s at least, 10 at most, and a tap or a button goes past it. Not in safe mode | `sys/splash.c` |
| The watch face | the time as large as the glass, taking turns with what the user picked: the date, the lights that are on, a temperature, a humidity | `sys/tall.c`, `sys/face.c` |
| The panel, right of the face | the devices as cards, up to four a page and a page or more a room, those in no room last; the room's name beside the time. [Below](#the-panel) | `hub/panel.c`, `sys/home.c` |
| Settings › Clock shows | what takes turns with the time, and how often | `sys/tall.c` |
| Settings › Buttons | what each button does: pressed, pressed twice, held | `sys/buttons.c` |
| Settings › Language | English or Spanish, there and then on every screen; the usual rooms and the names the hub gave follow it, the user's own don't | `sys/lang_ui.c`, `core/lang_es.c` |
| Home | the devices by room. A tap switches what switches, opens what has only a value; holding one opens its page. The rooms are in the blind of the top bar's button; Settings is a row, Add device the bottom button | `hub/hub.c` |
| A device | its state, name, room, brightness, how well it is heard, its battery, maker and model, Remove | `hub/device.c` |
| A device › History | what it measured: the last 24 hours, 7 days, 30 days; a finger on the curve reads it, the bottom button is its next value | `hub/history_ui.c` |
| A light, blinds, a thermostat | the value as the whole screen | `hub/control.c` |
| Add a device | a search of three minutes; the devices as they come, to be named with a tap | `hub/pair.c` |
| Settings › Zigbee | the network, the radio's channels, Start over | `hub/pair.c` |
| Settings › Zigbee › Drivers | the files that say how a device strays from the standard: those installed, those on the memory card | `hub/drivers_ui.c`, `hub/drivers.c` |
| Settings › History | how long the measurements are kept (nothing, 24 hours, 7 days, 30 days), of which devices, and Erase | `hub/history_ui.c` |

A swipe up on the face opens Home, and so does the middle button there. The left button shows the notifications, and again the
clock; the right one the panel, and again its next page (after the last, the first). What each button does is the user's (Settings › Buttons, `sys/buttons.c`), and one of
them can switch a light or a plug, also with the screen off. Water or smoke turns the screen on, says where, and rings until it is
answered.

What can wait but has to be done is told once, in silence, and leaves the screen off if it was: a battery at 15 % or less (told again only after it has been
at 20 % or more), and a device on a battery that is heard no more (25 hours, or it left). The glass's edge swells in yellow over whatever shows, then on the clock every
7 s, until the notifications have been seen ([docs/components.md](../../docs/components.md#notification)). A new battery, or the device back, takes it out
of the list. One with power that is off at the wall isn't told of: that is somebody's switch. The hub remembers what it told until it restarts; then what is still so is
told again.

Rows are built when the list of things changes, and a page's memory is made when it opens and freed once it has left.

## The panel

What the web page shows of a home, on the glass (`hub/panel.c`). Its pages are pages of the home's pager (`sys/home.c`), between the
face and any app's tile, so the finger, the springs and the return to the clock are the pager's.

- **A page** is the next four devices of one room, in the list's order. Another room starts another page. Four are two rows of two,
  three have a wide one under them, two are wide and one takes the page: there is never an empty place.
- **The room's name** goes before the time, as much of it as fits, then "…". Devices in no room have none. The dots at the bottom
  are the panel's pages alone, and stay.
- **A card** has the icon and the name, the main thing the device says, the rest under it, and the last 24 hours of what it
  measures as a line: the temperature, else the power, else the humidity. On, open or moving, it takes the highlight colour; water or
  smoke, red. One that doesn't answer says so, over the last it said. A battery at 15 % or less shows in yellow.
- **A tap** does what it does in the list (`hub_tap`), and a hold opens the device's page.
- **The lines** are 36 points of 40 minutes, a byte each, for the page that shows and the two beside it (600 bytes in all). One is read
  from flash a frame, the page's own first, and again when something new was kept.

A round glass has no room for four cards, so it has no panel, and its button opens Home.

## From a radio frame to a row

```
zb_port.c   the stack (esp-zigbee-lib, its own task)  ─ queue of news ─►  zigbee.c   what frames mean, who the devices are
zb_fake.c   the simulator's devices, in its place                              │  fig_thing_report
                                                                               ▼
                                         core/things.c   one list of things, with the user's names and rooms
                                                                               ▼
                                                          hub/*.c   the screens (fig_things.h only)
```

The screens never see Zigbee, so another protocol is another driver beside this one (`fig_things_driver_t`: `.set`, `.join`,
`.forget`, `.about`).

**Why the frames are read here and not by the library.** `esp-zigbee-lib` has its own cluster layer, but only on the chip.
With the frames raw, the simulator runs the same code as the board, on Windows too, with devices that are slow, silent,
that leave or that report nonsense. The library still does what only it can: joining, keys, routes, the parents of devices
that sleep, and the Zigbee Device Object.

## The network

- **Made with the first device.** Until then the stack isn't started and its 50 KB are free. The first Add device listens
  to the sixteen channels, picks the quietest one that Zigbee devices like (`fig_radio_best`) and forms the network there.
  From then on it starts at boot.
- **Open only while somebody is looking.** Devices may join for 180 s, while the pairing page shows and the screen is on.
  Leaving the page closes the network.
- **Keys.** The hub is the trust center and makes the network's key. A joining device gets it under Zigbee's well-known
  link key, as in every Zigbee 3.0 home that doesn't use install codes: a radio listening in those seconds could learn it,
  which is why the network is open so little. Devices from before Zigbee 3.0 (the first ones of Aqara and IKEA) never ask
  for a key of their own, so the hub doesn't demand it.
- **One radio for two networks.** Wi-Fi and 802.15.4 share the antenna and take turns (`esp_coex_wifi_i154_enable`); while
  Zigbee runs, Wi-Fi keeps to its modem sleep (`core/pm.c`). The hub's own Wi-Fi use is small: the time.
- **Kept** in the partition `zb_storage` (the network, its keys, its members) and in the store (the devices as the hub knows
  them, their names and rooms).

## A device's life

1. It joins, and is asked for its endpoints, each one's clusters, and its maker and model.
2. What it has makes **things**: a double switch is two, a motion sensor with a thermometer is one. Clusters used: On/Off,
   Level, Color (white only), Window Covering, Thermostat, Temperature, Humidity, Occupancy, IAS Zone (doors, motion,
   water, smoke), Electrical Measurement or Metering, Power Configuration, and Aqara's own attribute reports.
3. Each cluster is bound to the hub, told when to report, and read once. An alarm sensor is enrolled. A device with a driver
   is told what that says too, and what it says is read the driver's way.
4. It speaks for itself from then on. After the hub changes something it is read again 2 s later (20 s for blinds), so the
   screen ends up showing what really happened.
5. **Not answering.** One with mains power that is quiet for 15 minutes is asked; silent, it shows "Not answering" and is
   asked every five minutes, and when its page opens. One on a battery is given 25 hours.
6. A device that leaves on its own (its reset button) stays in the list as "Not answering" until it is removed, so its name
   and room are there if it comes back.

Every length in a frame is checked before it is read. `h4-chance.scn` sends ten thousand frames and arrivals made of chance
under AddressSanitizer (`make asan`), and half a million were sent once, with eight seeds. One that came and never answered
keeps its place among the 40 only until a real device needs it.

## What the devices measured

Temperatures, humidities and watts are kept on flash (`hub/history.c`), 7 days of every device's until the user says otherwise.

- **Two rings a value**, in a store of their own (`history`), apart from the devices': the last 24 hours, **a mean every ten
  minutes** (144 numbers of 16 bits, 296 bytes); and, when more is kept, **each hour's lowest and highest** for 7 or 30 days
  (0.7 or 2.9 KB). The mean is over time, not over reports: a sensor that said 20° for a third of the ten minutes and 26° for the
  rest gives 24°, however often it spoke. A short peak of watts is therefore lower in the day's line than in the week's band.
- **Written whole** each time, a value a frame and never during a transition. A thermometer with humidity writes about 0.2 MB a
  day at 30 days, on a store of 1.2 MB that spreads its writes over its sectors.
- **30 values at most**, two keys each: the C6's store has 64 keys for one app. Past them Settings › History says there is no room.
- **With the screen off** the loop wakes when the ten minutes are over (`hist_frame()` says when, beside Zigbee's next step). It takes
  the clock's word for the time: without it nothing is kept, and with the clock put back what was later goes.
- **A power cut** loses ten minutes at most. The hours it cut are made again from the day's ring.
- **Where nothing was heard the line is cut.** Up to half an hour is joined: a battery sensor may be silent that long after a restart.
- **A device removed** takes its history with it. One not kept any more leaves what there was, until it is older than what is kept or erased.

### What a plug has used

A plug that measures power usually counts its energy too (the metering cluster, 0x0702), and goes on counting with the hub off. So the hub adds nothing up from the watts: it reads the
counter (`hub/zigbee.c`), every five minutes and as the plug's page opens, for few of them report it.

- **How it counts** is asked first (its unit, its multiplier and its divisor). Tuya's plugs have no divisor or say 1, and count hundredths of a kWh: a maker that begins with `_TZ` and says nothing
  else is taken so. A real Nous plug does: its unit is kWh, it knows no divisor, and another hub's figure for it was a hundredth of its count. Some count thousandths: a
  driver says so (`energy scale 0.001`).
- **What is kept** (`hub/energy.c`) is the counter **at the end of each day**, for a year: 1.5 KB a plug, in a store of its own (`energy`). A day is the difference between two, which stays right
  whatever happened between them; a day whose end nobody saw is kept as not known, and today is then counted from when the hub was back.
- **Written** when a day ends and once an hour while it moves: a power cut loses no energy, only on which side of midnight it was.
- **A counter that goes down** isn't believed for eleven minutes: some say 0 now and then. If it stays down it began again (a reset plug), and what is kept goes on from where it was.
- It follows Settings › History: with it off, or for a device that isn't kept, its page has the total alone. "Erase" and removing the device take it too.
- On its page here: today and the total. What it used in 24 hours, 7 and 30 days and a year is on the web ([link.md](link.md)).

## What it doesn't do

- **Colour.** A colour bulb has its brightness and its white, not its hues.
- **Tuya's own protocol without a driver** (cluster 0xEF00: many cheap thermostats, blinds and presence sensors that call
  themselves `TS0601`). They join and show as a device with nothing to say, until a text file says what their data points are:
  [docs/drivers.md](../../docs/drivers.md).
- **Remotes and wall buttons** as such: they join; what they press does nothing yet.
- **Automations, scenes, groups.** Every light off is a command to each.
- **Updating a device's firmware**, Green Power, Touchlink, install codes.
- **Anything over Wi-Fi** but the time, the weather ([weather.md](weather.md)) and the devices on the web, seen and, if its owner allows it, switched ([link.md](link.md)): no Home Assistant, no voice
  assistant, nothing commanded from afar.
- At most 40 things, and 32 devices with the hub itself as their parent; more join through a plug or a bulb with mains
  power, which routes.

## What comes next

1. **More real devices.** Pair one of each kind, and compare what the console's `zb` says with what `zigbee.c` expected; the
   thermometer did as its copy in the simulator does. Two more models are played with the descriptors real ones gave another hub
   (`h5-real.scn`), and one of them, the Nous plug, is in a real home since: it says that its watts are tenths.
2. **Which thermometer the face shows**, once a home has several: now the first in the list.
3. **Notices that compare two things** ("it is warmer outside than in"), the first automation a real home asked for: the outside is known
   now, from the weather.
4. **A real Tuya device** with a driver ([device-files.md](device-files.md)): so far only made-up ones.
5. **Thread**: not beside Zigbee on this chip. The review, with what it takes and the ways there are: [thread.md](thread.md).
6. **Matter.** A controller keeps certificates and a session for each device over Wi-Fi and Thread. Whether that fits in
   what is left of this chip's 512 KB wasn't measured, and it is doubtful. What surely fits is a panel for a controller that
   lives somewhere else in the house, as a driver over the HTTPS client.

## Why the radio's code isn't on the memory card

A C6 runs code from its flash or its RAM, nowhere else: code on a card would have to be copied to one of them first. In RAM
it doesn't fit. In flash it would take the room it takes now, and flash isn't short: Zigbee's library is about 250 KB of a 3.7 MB
firmware, and a slot has 1.3 MB free. What is short is RAM (about 150 KB free with Zigbee and Wi-Fi up; Zigbee takes some
50 KB while it runs), and a card doesn't change that. What isn't used costs no RAM now either: the stack starts only
when there is a network.

Good uses of the card: drivers (it is where they come from today), a copy of the devices' names and rooms, a longer record of what they measured, and whole firmwares to
install from it. If Thread or Matter ever don't fit beside Zigbee, that last one is the way: a firmware for each, on the
card, one installed at a time.

## The console and the simulator

`zb` lists the network and its devices, `zb open [S]` and `zb close` let devices in. The simulator's words (`zb add bulb
lamp`, `zb say`, `zb mute` …) are in AGENTS.md; `tools/host/scenarios-480/h1-devices.scn`, `h2-network.scn`,
`h3-forget.scn`, `h4-chance.scn`, `h5-real.scn`, `h12-drivers.scn` and `h13-history.scn` play all of the above; `h5` with the descriptors of real
devices. `driver` lists the drivers, and `driver watch` prints what every device says; `history` says what is
kept of each value (in the simulator `history sim HOURS` makes some up).
