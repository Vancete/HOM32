# AGENTS.md: working on HOM32

This file is for a coding agent (Claude Code, Codex or another) and for people changing this firmware. HOM32 is a small
home automation hub: a Zigbee coordinator with a touch screen, on the **Waveshare ESP32-C6-Touch-AMOLED-2.16** (480 × 480
square AMOLED, three buttons, no PSRAM). It is built on figOS, a small-screen OS in C that looks and moves like Wear OS 6.
There are no apps to install and no launcher: one firmware, whose screens are in `components/figos/hub`. figOS's two
ESP32-S3 boards still build; they have no 802.15.4 radio, so their hub has no devices.

**Names.** The product is HOM32: that is what the screen, the commands (`bin/hom32`) and the documents call it. What came from
figOS keeps its names in the code: `components/figos`, the prefix `fig_`, the variables `FIGOS_*`. Nothing the user sees says
figOS, except where it is credited (README, NOTICE, TRADEMARKS).

## Rules at a glance

1. Colour, type, spacing, shape, size and motion come only from tokens ([below](#colour-type-spacing-and-motion-tokens)).
   Numbers left in a screen are places on the glass.
2. Use a toolkit component before drawing your own ([Toolkit](#toolkit-fig_widgetsh-fig_listh-fig_dialogh),
   [docs/components.md](docs/components.md)). [docs/patterns.md](docs/patterns.md) has the rules for lists, empty,
   waiting and error states, and destructive actions.
3. A button at the bottom of the screen is always the one EdgeButton.
4. The top bar has one blind button and pushes no page ([The top bar](#the-top-bar-and-its-blind-fig_top_barh-fig_menuh)).
5. Nothing blocks. Everything runs on the frame loop: keep state and compare `fig_now()`; no delays, tasks or sleeps.
6. The hub's screens know devices only through `fig_things.h`, never Zigbee. Zigbee's frames are in `hub/zigbee.c`, and
   Espressif's library is called only in `hub/zb_port.c`.
7. Whatever came over the radio is untrusted: check every length before reading it. After a change there, or to who frees a
   buffer: `make -C tools/host BOARD=waveshare-c6-amoled-2.16 asan`.
8. Memory is about 200 KB in all. Make a buffer when its page opens, free it once the page has left, handle NULL.
9. Every word on screen goes through `TR` and has its Spanish ([Words](#words-and-languages-fig_langh)); `tools/check-lang.py` says what's missing.
10. A change to a screen has a scenario that plays it (`tools/host/scenarios-480/h*.scn`), and you have looked at its sheet.
11. `bin/hom32 check` passes before a change is done.

## What is where

| Path | What |
| --- | --- |
| `components/figos/hub/` | the hub: `hub.c` (the devices by room, the face's values, the water and smoke alarm), `panel.c` (the devices as cards, right of the face), `control.c` (a light's brightness and white, blinds, a thermostat), `device.c` (one device: name, room, Remove), `pair.c` (Add a device, the network's page, the radio's channels), `drivers.c` with `drivers_read.c` and `drivers_ui.c` (drivers: `.hom` text files that say how a device strays), `history.c` and `history_ui.c` (what the devices measured, and its charts), `energy.c` (each meter's counter at the end of each day), `weather.c` and `weather_ui.c` (a city's weather, and the search for the city), `link.c` and `link_ui.c` (HOM32.link: the home on a web page), `orders.c` (what is asked of the devices there), `rows.c` (rows of a page), `zigbee.c` (the devices as Zigbee knows them), `zb_port.c` (the stack) |
| `components/figos/sys/` | the system: `os.c` (the frame loop), `nav.c` (screens), `face.c`, `home.c`, `settings_app.c`, `bright.c` (the brightness and its curve), `buttons.c` (what the buttons do), `wifi_ui.c`, `lang_ui.c` (the language), `colour_ui.c` (the one colour of the screens), `keyboard.c`, `qs.c` (quick settings), `recovery.c`, `splash.c` (HOM32 and a ring while Wi-Fi brings the time), `tour.c` … |
| `components/figos/ui/` | the toolkit: lists, dialogs, sliders, the circular controls, the top bar, the glass's outline |
| `components/figos/core/` | the boards, drawing (`gfx_bands.c` on the C6), text, theme, audio, settings, store, Wi-Fi, the things (`things.c`), the radio's scan (`radio.c`), the words' Spanish (`lang_es.c`), the console |
| `components/figos/include/` | the public headers; `figos.h` brings them all |
| `main/main.c` | registers the hub and starts the system |
| `tools/host/` | the simulator and the tests ([tools/host/README.md](tools/host/README.md)) |
| `design/os/hub.md` | how the hub and its Zigbee side work, and why |
| `design/os/esp32-c6.md` | the board, drawing without a frame buffer, memory, flash |

## The loop

You do not need the board. The simulator runs the whole firmware on Windows or macOS, with its Zigbee devices played.

```bash
bin/hom32 sim                          # a window: mouse = finger, Up/Down = buttons, Esc quits
bin/hom32 sim h1-devices               # a scenario, headless: the contact sheet, films, a GIF, the budgets
bin/hom32 sim --headless &             # driven by you:
bin/hom32 dev zb add bulb              #   a made-up device that wants to join (below)
bin/hom32 dev open home
bin/hom32 dev touch Add device         #   a tap on the words
bin/hom32 dev shot after               #   → ok /…/after.png (open it to look)
bin/hom32 dev quit
bin/hom32 check --quick                # lint + the hub's scenarios against the checks and budgets
bin/hom32 check                        # the same + the harness's tests for the three boards, side by side
```

On Windows write `bin\hom32`. Run them from the repository root; the paths they print are absolute, and the PNGs are there
to be looked at. Every change goes edit → `bin/hom32 sim SCENARIO` → look at the sheet → fix → repeat. An MCP server has the
same verbs: `bin/hom32 mcp`.

**With the board plugged in, look at it too.** The same words work on it:

```bash
bin/hom32 dev --target board open home
bin/hom32 dev --target board shot home          # what was sent to the panel
bin/hom32 dev --target board console zb         # the network and its devices
bin/hom32-board flash                           # build and flash (told apart from other boards by its chip)
```

When a person sees something a shot doesn't, believe them.

## The devices (`fig_things.h`)

One list of the home's things for every screen, whatever they speak. A **driver** reports what there is and carries out
what is asked; Zigbee is the first one, and Thread, Matter or Home Assistant would be others beside it.

```c
for (int i = 0; i < fig_things_count(); i++) { const fig_thing_t *t = fig_things_at(i); /* t->kind, ->has, ->can, ->reachable */ }
if (fig_things_version() != seen) { … }                      // build rows then, not every frame
fig_thing_set(t->id, FIG_THING_LEVEL, 0.6f);                 // shows at once; the driver's next report says what came of it
fig_thing_words(t, b, sizeof b); fig_thing_icon(t);          // "On, 60 %", FIG_ICON_LIGHTBULB: the same words everywhere
fig_things_driver(&DRV); fig_thing_report(&DRV, &t);         // a driver's side: .set, .join, .forget, .about
```

`.has` is what a thing has said so far, `.can` what can be asked of it. The user's names and rooms are kept by
`core/things.c`, whatever the driver calls the thing. All of it is on the frame loop.

The usual rooms and the kinds' names ("Kitchen", "Light 2") are the hub's own words, so they follow the language; what the user
typed never does.

### Zigbee (`hub/zigbee.c`, `hub/zb_port.h`)

- `zb_port.h` is a thin port: start the coordinator, let devices in, ask for endpoints and clusters, bind, send a frame,
  and a queue of news. `zb_port.c` does it with `esp-zigbee-lib` 2.1 on the C6; `tools/host/src/zb_fake.c` plays it in the
  simulator with the bytes a radio would bring.
- `zigbee.c` speaks the Zigbee Cluster Library over it. A device joins, is asked for its endpoints, clusters, maker and
  model; what it has makes one or more things; its clusters are bound, told when to report, and read once. It is kept on
  flash (`fig_store.h`, keys `zb/` and its address).
- **A new kind of device**: its cluster in `slot_from()` of `zigbee.c`, which turns clusters into `FIG_THING_*` bits; how it is
  read and reports in `VALUES[]`; what its report means in `heard_attr()`; what it can be told in `zb_set()`; a made-up one in `zb_fake.c`; a line in `h1-devices.scn`.
- **A driver** ([docs/drivers.md](docs/drivers.md)) is a text file (`.hom`) for a device that strays from the standard: a scale, a maker's
  attribute, Tuya's data points (cluster 0xEF00). `d->k` stays what the device said; `kind_of()`, `fn_of()` and `got()` lay the
  driver over it, so use those and not `d->k.s[i].kind` or `.fn`. A new word goes in `drivers_read.c`, its cases in `drv_cases()` of
  `tools/host/src/fuzz.c`, and in the manual. `bin/hom32 driver FILE` checks one, `bin/hom32-board driver FILE` installs it.
- The stack starts at boot only when a network exists. The first pairing scans the channels (`fig_radio_scan`), picks the
  quietest (`fig_radio_best`) and forms a network on it. Devices may join for 180 s, and only while the pairing page shows.

### What the devices measured (`hub/history.h`)

`history.c` keeps each temperature, humidity and watts of the list (`fig_things.h`, no Zigbee) on flash: a mean every ten minutes for
24 hours, each hour's lowest and highest for 7 or 30 days ([design/os/hub.md](design/os/hub.md#what-the-devices-measured)). **Another value
to keep** is a row of `WHAT[]` there and of `WHATS[]` in `history_ui.c`, with its words in `what_name()` and `hist_words()`. The hub's app has
one wake time (`fig_wake_at` keeps the last one asked for), so `fig__hub_frame` asks for the earliest of `zb_frame()`'s, `hist_frame()`'s and `link_frame()`'s: a
new thing that needs the loop with the screen off returns its time there too.

A plug's kWh (`FIG_THING_ENERGY`) are its own counter, read every five minutes, and `energy.c` keeps it at the end of each day for a year
([design/os/hub.md](design/os/hub.md#what-a-plug-has-used)): never add energy up from the watts. `nrg_today()` is today's.

### The weather (`hub/weather.h`)

`weather.c` asks Open-Meteo for a city's weather over `fig_http.h` ([design/os/weather.md](design/os/weather.md)): every half hour while the
screen is on, never before the user has picked a city. `wx_now()` is the last answer, `wx_fresh()` whether it is still the weather now
(three hours), `wx_version()` moves with both. What comes back is untrusted like the radio's: each number has its bounds, each text goes
through `plain()`, which leaves what the fonts have. "Weather data by Open-Meteo.com" stays on its page: the licence asks for it.
Its answers in a scenario are files (`http reply v1/forecast 200 weather/night.json`); `console weather age HOURS` makes the last one older.

### The home on the web (`hub/link.h`)

`link.c` sends the devices and what they measured to a page anyone can sign in to with Google ([design/os/link.md](design/os/link.md)). Nothing goes
before the user has asked for a code on the glass (Link) and somebody has typed it on the page, and nothing is asked of the devices from there before they turn Web control on, on the glass: then the hub keeps one connection open
(`fig_events_open`), and each order that comes is checked and carried out in `orders.c`. **Another thing to ask for** is a row of its `WHAT[]`, a bit of `CAN` in `link.c`, a line in
`h19-control.scn`, and `public/orders.js` and `database.rules.json` in the page's project. The page is another project, `hom32-link` (not published yet; beside this folder on its owner's computer), with the database's rules and its own tests.
**Another value of a device** is a line in `add_things()` and in `sums()` (what is worth sending at once) here, and in `thingsOf()` of its `public/series.js`; another kept over
time, a row of `WHAT[]` in both. What the rules let a hub write is theirs to say: a new field goes in `firestore.rules` there, published first.
The tokens are never printed.

`fig_radio.h` is the scan alone: `fig_radio_scan()`, `fig_radio_last()`, `fig_radio_best()`. Once the network is up the
radio is the stack's, and a scan answers `FIG_ERR_BUSY`.

### A page of rows (`hub/hub.h`)

`hub_rows_new(max)` when the page opens (`hub_rows_grow(&R, max)` when its rows can become more: a list points into itself, so
never copy one), `hub_rows_begin`, `hub_row(R, kind, tag, icon, label, sub)` …, `hub_rows_end`,
`hub_rows_hit` in the tap, and `hub_rows_sweep(&R, &SCREEN)` each frame, which frees it once the page has left the stack.
A block of the system's pages does the same with `fig__page_sweep` (`sys/fig_device.h`): walk through every page and the memory comes back.

## How the screens fit together

- **The root is the watch face.** A swipe up, or the middle button there, opens the devices (`FIG_SCREEN_HUB`), over it. A swipe
  right shows the notifications, down the quick settings, left the panel.
- **The panel** (`hub/panel.c`; [design/os/hub.md](design/os/hub.md#the-panel)) is the devices as cards, up to four a page, a page or more a room, its name beside the
  time. Its pages are the home's pager's (`FIG_PAGE_PANEL` on, `sys/home.c`), not a screen: its colours, what a card says of a kind (`say()`) and the line of its last 24
  hours are in `panel.c`. A tap on a device is `hub_tap()`, here and in the list. A round glass has no panel.
- **On the devices**, a tap switches what switches and opens what has only a value; holding a device opens its page. The
  top bar's button is the room, its blind the rooms. "Settings" is a row of the list, "Add device" its EdgeButton.
- **The Zigbee network's page** is a row in Settings. Wi-Fi is there too: a list of networks and the password typed on
  `sys/keyboard.c`. There is no set-up from a phone.
- A text the user types: `fig_keyboard_open` (`sys/keyboard.h`), on the glass, also for a device's name.

## Buttons and gestures

design/round-shell/nav-model.md has the reasoning.

| Input | What it does |
| --- | --- |
| Top button (PWR; the middle one of the C6's three) | "Clock": over a dialog, quick settings or the power menu: puts it away; else the screen's `.top_press`, else the app's `.on_top_press` (a light's page switches it); not taken: the watch face, and from the face itself the devices. Held 10 s it always cuts the power (the PMU does it) |
| Bottom button (BOOT; the left one) | "Notifications", from everywhere, and from them the watch face (a board with two buttons: "Devices"); two presses within 250 ms: the screen off; held 500 ms: the power menu (Restart, Turn off, Cancel) |
| Side button (the right one) | "Panel", at once, also with the screen off; pressed again, its next page, and after the last the first |
| Swipe down from the top edge (56 px) | on the face, its notifications and tiles: quick settings. Inside the hub: the top bar's blind |
| Swipe right | back, from anywhere; under `FIG_SWIPE_CONTENT` only from the left edge band (32 px) |
| Swipe up on the face | the devices |
| Swipe right on the face | the notifications |
| Swipe left on the face | the panel (then the tiles of apps that have one: only a test's) |
| Tap on the Tall face | the next of the values that take turns with the time |
| Any press or tap with the screen off | turns it on, and does nothing else (but a button that switches a device does that too) |

**What a button does is the user's** (Settings › Buttons, `sys/buttons.c`): the table is how they come. Each one's press, two
presses and hold is Clock, Notifications, Panel, Devices, Quick settings, Screen off, Power menu, Nothing, All lights off or a device switched. The
screens' `.top_press` belongs to "Clock", on whichever button that is; `.top_hold` stays the top button's. **A new action** is a
`DO_*` in `sys/buttons.h`, its word and its row in `buttons.c`, what it does in `button_do()` of `os.c` and a line in
`h9-buttons.scn`. Safe mode, five presses at boot and the tour don't look at the choices.

**How a drag is read** (one recogniser for every screen; design/round-shell/nav-model.md §4): past the 16 px slop the
OS first decides whether the gesture is its own. Its own gestures are the top edge's pull down (the blind, or quick
settings), quick settings' own close (a stroke up anywhere on them) and the left edge's back. Then the axis
locks when one component is 1.4× the other (between, it waits to 32 px; a finger that landed on the rim always waits
to 32 px), and a horizontal lock to the right is back under `FIG_SWIPE_BACK`. Everything else is your screen's: its
`.drag` gets `FIG_DRAG_BEGIN` with the axis, and keeps the finger until it lifts (no axis switch). Your screen never sees a
gesture the OS took; a `.raw` screen sees samples while the OS hasn't decided, then `raw(false)` with
`fig_nav_raw_cancel()` true when it takes one. A cancel (the screen locked) springs back and never commits.

**A button at the bottom of the screen is always an EdgeButton** (the bowl concentric with the glass), never a pill
or rectangle clipped by the edge. Use, in this order:
1. the screen's bottom action: `.edge_action = my_edge` (returns the label, sets `*icon` and `*tonal`; NULL: none now)
   and `.edge_tap = my_tap`. The OS draws it (`FIG_EDGE_ACTION_H`: 72 px on the C6's square glass, 112 on a round one) through
   the screen's transform, presses and hit-tests it, and makes the click. What a screen has over it is laid out from
   `FIG_EDGE_TOP`, its top edge;
2. a list's action at its end: `fig_list_footer(L, icon, "Label", tonal)` before `fig_list_reset`. The list reveals
   it as an EdgeButton at its end; `fig_list_hit` returns `FIG_LIST_FOOTER` for it ("Add device", "Clear all");
3. by hand, only for something those can't do: `fig_edge_button(f, a, h, icon, "Label", tonal, pressed)` with
   `fig_edge_button_hit(h, x, y)` (the same outline, grown to a finger's 96 px), or `fig_edge_button_stacked`.
**Its content**: an icon alone, or a label of one or two words (11 characters at most: the lint fails more), or both when
they fit. Pick one form and keep it in every state.
The bowl keeps its shape under every transform (push, sheet, page, dialog) and state. A wide pill whose bottom reaches
the last 50 px of a screen at rest is logged as an error at run time (so `hom32 check` fails), and the lint fails a
wide `fig_rrect`/`fig_button_draw` written there. A list's ordinary last row needn't be an EdgeButton; its action is.

There is no back button: back is the swipe.

**With the screen off** the frame loop sleeps (design/os/power.md); a button, a touch or an event of the radio wakes it.
`on_frame` runs then only at the time asked for with `fig_wake_at(&HUB_APP, t)` (`zigbee.c` asks for its next step). The
network lives on: the radio is never turned off while there is one.

**The screen goes off by itself** after Settings › Display › Screen off after (15 s at first). "Never" keeps it on: after a
minute untouched the clock comes back from any page or dialog, and it moves by up to 3 px over the minutes, for the AMOLED's
sake (`rest()` in `os.c`).
**The brightness is what the user chose** and nothing changes it by itself, neither a rest nor the last seconds before the
screen goes off: don't dim it from anywhere. It goes by the hour only when they turn that on (Settings › Display › By the
hour, `sys/bright.c`): a curve of eight points they draw with a finger. `expect brightness PCT` checks it in a scenario.
A screen that must stay on says so every frame with the condition (`fig_screen_keep_on(&APP, pairing)`), and the OS turns
it off anyway 10 minutes after the last touch. The lint fails a constant `true`.

Also: `fig_now()` (seconds since boot), `fig_notify(app, title, text, on_tap, ctx)` (a card for 4 s, kept in the list to
the right of the face; `fig_notify_with` copies up to 32 bytes for `on_tap`). One the user has to act on, such as a low battery, is
`fig__note_important` (`sys/fig_notify.h`): silent, with the glass's edge swelling in yellow until it has been looked at. Another of those is a line in
`watch_cells()` of `hub/hub.c`, or beside it, and in `h17-notices.scn`; the console's `notify home !TITLE|TEXT` makes one.

## Screens and navigation (`fig_nav.h`)

```c
static const fig_screen_t HOME = {
    .name = "name",                      // shows in hom32 dev info and the budgets' report
    .app = &NAME_APP,                    // its colours and buttons
    .time = false,                       // TimeText: the hub's devices and the system's screens show it
    .enter = home_enter,                 // pushed (build lists here)
    .step = home_step,                   // each frame while visible (springs, lists): dt seconds
    .draw = home_draw,                   // void draw(const fig_xf_t *f, float a): everything, through f, at alpha a
    .press = home_press,                 // a finger down/up (pressed state layers)
    .tap = home_tap,                     // a tap (x, y in screen px)
    .drag = home_drag,                   // a drag past the slop (lists take vertical ones)
    .top_press = NULL,                   // bool top_press(void): the top button pressed while it's on top (true: taken)
    .top_hold = NULL,                    // bool top_hold(int event): held 360 ms / let go (true: taken)
    .ctx = NULL,                         // the screen's own pointer: fig_nav_current()->ctx in shared callbacks
    .edge_action = home_edge,            // const char *edge(int *icon, bool *tonal): its bottom action's label (NULL:
    .edge_tap = home_edge_tap,           //   none now), drawn by the OS as the EdgeButton; void edge_tap(void)
    .swipe = FIG_SWIPE_BACK,             // or FIG_SWIPE_CONTENT: left-to-right swipes are its own (the left edge's
                                         //   back stays)
    .top_bar = bar_now,                  // const fig_top_bar_t *bar(void): its top bar (above), drawn, pressed and opened by the OS
    .draw_moving = ball_draw,            // a small part that moves every frame, over .draw, and its box:
    .moving_box = ball_box,              //   bool box(int b[4]); only that box is redrawn and sent (below)
    .swipe_claim = claim,                // bool claim(float x, float y): true when a horizontal drag from there is the
                                         //   screen's, not back: a slider in a row, a dial (the pill slider, below)
    .field = 0,                          // a colour field (FIG_FIELD_*, below): the glass filled under .draw, the top
                                         //   bar's capsule in the field's tone; 0: black
};
fig_nav_push(&HOME, FIG_ENTER_PUSH);             // or FIG_ENTER_SHEET (from the top), FIG_ENTER_RISE (from the bottom)
fig_nav_back(); fig_nav_home() /* the face */; fig_nav_hub() /* the devices */; fig_nav_jump(NULL);  fig_nav_showing(&HOME); fig_nav_top();
fig_nav_open_from(cx, cy, r);                // the next push grows out of that circle and swipes back into it
fig_nav_current();                           // the screen whose callback runs now (one set of callbacks for several screens)
fig_nav_gesture(x0, y0, dx, dy);             // a .raw screen's drag past its slop: the OS's decision now (it reads its own
                                         // gestures first anyway); true when the OS took it
```

Draw **only** through `f` and `a`: transitions scale, slide and fade your screen by handing you a transform. The
toolkit's calls all take `f` and `a`. For raw shapes use `FIG_X(f, x)`, `FIG_Y(f, y)` and multiply sizes by `f->k`
(`fig_gfx_arc`). The OS reads the buttons' system roles, the top edge, the left edge and the
left-to-right swipe itself (above); don't. A `.raw` screen sees every sample and reads its own gestures, except those
the OS takes (it is told by `raw(false)` + `fig_nav_raw_cancel()`).

**A small moving part over a still screen** (a ball over a maze, a cursor over a map): put the still part in
`.draw` and the moving one in `.draw_moving` (drawn over it, same `f` and `a`), and give its box with
`.moving_box(int box[4])` (screen px at rest, everything it may touch; false: nothing now). While the screen is on top
and still and nothing else changed (the OS hashes the frame without the moving part), the OS redraws and sends only that
box and the last frame's: a slider's edge sends its band alone. Anything else that changes (TimeText's minute, a press, a dialog, a transition) gets a whole frame.
`hom32 check` compares every scenario frame by frame with a full re-render.
**Several moving parts far apart** (a ball at the rim and a score in the middle): `.moving_boxes = boxes` with
`int boxes(int b[][4], int max)` (up to `FIG_MOVING_MAX`) instead of `.moving_box`; each box (and last frame's) is
redrawn under its own clip in one frame and sent on its own, near ones merged, at most 3 a frame.

**Unchanged frames aren't drawn.** At rest the OS draws a frame first as a probe (each drawing call only hashes what it
would draw) and skips it when it equals what the panel shows: nothing is drawn or sent. So draw must be a function of
your state: don't count frames or advance animations in `draw` (do it in `step` or `on_frame`, which run every frame),
and expect `draw` to be called twice in a frame that changes after a rest.

## The top bar and its blind (`fig_top_bar.h`, `fig_menu.h`)

design/round-shell/top-bar-pattern.md is binding. The bar is what a screen puts on its top edge, where TimeText is: one
**blind button** (`FIG_SLOT_BLIND`: a capsule with an icon and the current choice, no chevron), TimeText beside it
(`FIG_SLOT_TIME`), and rarely a **status** (`FIG_SLOT_STATUS`: plain text, no icon, no tap). A tap or a pull down opens the
blind: a menu's rows, which grows out of its button and keeps its handle. The bar never pushes a page.

```c
static const fig_top_bar_t *bar(void)                        // built each call, from state
{
    static fig_top_bar_t b;
    b = (fig_top_bar_t){ .n = 2, .slot = { { .kind = FIG_SLOT_BLIND, .icon = FIG_ICON_HOME, .label = room, .menu = &ROOMS }, { .kind = FIG_SLOT_TIME } } };
    return &b;
}
static const fig_menu_t ROOMS = { .app = &HUB_APP, .title = "Rooms", .count = room_count, .item = room_item, .pick = room_pick };
static const fig_screen_t MAIN = { …, .top_bar = bar };      // the OS draws, presses and opens it
```

A menu's rows by kind (`fig_menu_item_t.kind`): `FIG_MENU_CHOICE` (a radio), `_SWITCH` (toggles in place), `_ACTION` (the
blind folds, then `.pick`), `_SUBMENU`, `_INFO` (a fact). A blind has two rows or more. Its height is its rows' (`FIG_BLIND_FIT`),
`FIG_BLIND_FULL`, or a cap in px. `fig_menu_close()` folds it.

## The watch face and the tile (`fig_face.h`, `fig_tile_t`)

The face is **Tall** on the square glass (`sys/tall.c`): the time alone, in narrow figures 289 px tall, its colon beating once
a second. What the user picks in Settings › Clock shows takes turns with it, a few seconds each, under its name: the date, the
lights that are on, a device's temperature or humidity, the weather. **A new kind of value** is a kind in `value_page()`, a word in `read_settings()` and `save()`, a row in `build()` and a line in `h6-clock.scn`;
its characters must be in `VALUE_CHARS` of `tools/fonts/build-fonts.py` (figures and `. % ° -`).

The glass decides the face and nothing on screen changes it. A round one shows Modular; Bold, Companion and Card are only in the
console (`face md|bd|co|cd|tl`, until the next start). The OS draws every value of theirs itself. The hub gives them typed data
(`fig_comp_provider_t`: "Lights on", "Temperature") and says when it changes (`fig_comp_changed("home.on")`); at most 7 visible characters; no data is "--".
An app's tile (`fig_tile_t`, a page right of the face) draws the main slot (y 110…340), and the OS its title and its EdgeButton;
the hub has none.

## Toolkit (`fig_widgets.h`, `fig_list.h`, `fig_dialog.h`)

| Wear component | figOS call |
| --- | --- |
| ListHeader / ListSubHeader | `fig_list_header(f, a, "Title", w / 2, 32)`, `fig_list_subheader(f, a, "Today", 28, 32)` |
| Button (icon, label, secondary label, check/switch) | `fig_button_t b = { .icon, .label, .sub, .kind = FIG_BTN_FILLED/TONAL/CONTAINER, .trailing = FIG_TRAIL_* }`; `fig_button_height(&b, 414)`; `fig_button_draw(f, a, &b, x, y, w, h, r, 1, pressed)` |
| TransformingLazyColumn (chord mode) | `fig_list_t *L = fig_list_alloc();` set `L->n`, `L->h[i]`, `L->w[i]` (`FIG_ROW_W` for buttons), `L->r0[i]` (`FIG_RADIUS_L` for buttons), `L->draw`; `fig_list_reset(L, FIG_LIST_PAD_TOP, FIG_LIST_PAD_BOTTOM, false)`; forward `fig_list_step / _draw / _press / _hit / _drag` from the screen |
| EdgeButton | the screen's `.edge_action` / `.edge_tap`; a list's `fig_list_footer(L, icon, "Label", tonal)` (hit: `FIG_LIST_FOOTER`); by hand `fig_edge_button(f, a, h, icon, "Label", tonal, pressed)`, `fig_edge_button_hit(h, x, y)` |
| CompactButton | `fig_compact_button(f, a, x, y, icon, "Label", outlined, pressed)` |
| SwitchButton's switch, Slider, Stepper | `fig_switch`, `fig_slider` + `fig_slider_hit`, `fig_stepper` + `fig_stepper_hit` (an earlier style; a new slider uses the pill, below) |
| Pill slider, rim slider, split card | `fig_pill_t`, `fig_rim_slider_t`, `fig_split` (`fig_pill.h`; below) |
| Carousel, dot dial, twin wheels, mode dial, thermostat, completing ring, slice chart, cross pad | `fig_carousel_t`, `fig_dot_dial_t`, `fig_wheels_t`, `fig_mode_dial_t`, `fig_thermo_t`, `fig_ring_t`, `fig_slices_t`, `fig_pad_t` (`fig_circular.h`; below) |
| ScrollIndicator, PageIndicator, LevelIndicator | `fig_scroll_indicator`, `fig_page_indicator`, `fig_level_indicator` (lists draw their own) |
| LoadingIndicator (`fig_loading.h`) | every wait over about 0.5 s whose length isn't known: `fig_loading(f, a, cx, cy, FIG_LOADING_S/M/L, contained)` in `.draw_moving` only (never in `.draw`), `.moving_box` returning `fig_loading_box(cx, cy, size, b)`; words beside it say what it waits for ("Joining Home"), never "Loading"; contained in place of an icon's disc. A screen given to one wait, with a word or a picture in its middle: the ring, `fig_loading_ring(f, a, cx, cy, r, t)` and `fig_loading_ring_boxes` (`sys/splash.c`) |
| AlertDialog | `fig_alert_open(&(fig_alert_t){ .app = &NAME_APP, .icon = FIG_ICON_CLOSE, .title = "…", .text = "…", .on_confirm = yes, .on_dismiss = no })` |
| ConfirmationDialog | `fig_confirm_show(true, "Done", &NAME_APP)` (replaces an open alert; 4 s or a tap) |
| Close an app's alert unanswered | `fig_alert_put_away()` (its `.on_swiped` runs) |
| AlertDialog with its own buttons | `.dismiss_only = true` (× alone, centred), `.draw_content` + `.on_content_tap(x, y, ctx)`; `fig_alert_pressed(&x, &y)` for the pressed state (the power menu, `sys/power.c`) |
| Slide-up sheet (`fig_sheet.h`) | host screen: `fig_sheet_handle(f, a)` in draw, `fig_sheet_handle_hit` + `fig_sheet_open(&SHEET)` in tap, `return fig_sheet_host_drag(&SHEET, phase, axis, dx, dy)` in drag (raw: `fig_sheet_pull`); the sheet: a list screen with `return fig_sheet_drag(&SHEET, L, phase, axis, dy)` (a pull down at its top puts it away); its top handle: `fig_sheet_top_handle(f, a)` in draw, `fig_sheet_press` in press, `if (fig_sheet_tap(&SHEET, x, y)) return;` in tap (a drag from it closes from any scroll position, a tap closes), `L->clip_top = FIG_SHEET_CLIP` (rows cut under it) |
| TimeText | `.time = true`; `.lead` is a callback `const char *lead(void)` (a short status before the time), `.time_alpha` a callback `float time_alpha(void)` |
| ScrollAway (TimeText leaves as content scrolls) | automatic for `fig_list` screens; other scrolling content: `fig_nav_scroll_away(offset)` in `step` |
| Text | `fig_text(&TYPE_*, s, f, x, top, colour, a)`, `fig_text_c(…, cx, …)` centred; wrapped: `fig_layer(fig_text_layer(&FIG_TYPE_BODY_MEDIUM, s, wrap_w, max_lines, FIG_TEXT_CENTER), f, x, top, colour, a)` |
| Shapes, icons | `fig_rrect(f, x, y, w, h, FIG_RADIUS_*, c, a)`, `fig_circle(f, cx, cy, r, c, a)`, `fig_icon(f, FIG_ICON_*, cx, cy, FIG_ICON_SIZE_M, c, a)`, `fig_gfx_arc(FIG_X(f,cx), FIG_Y(f,cy), r*f->k, FIG_STROKE_* * f->k, a0, a1, c, a)` (radians, 0 at 3 o'clock, clockwise, round caps), `fig_divider(f, a, x, y, w)` |

Icons (`FIG_ICON_NONE` is 0: a zeroed struct has no icon): `FIG_ICON_CHECK CLOSE WIFI WIFI_OFF VOLUME VOLUME_OFF LIGHT_MODE MIC SETTINGS INFO BATTERY ADD REMOVE PLAY GROUPS
TIMER STOPWATCH PAUSE STOP LIST APPS POWER RESTART NOTIFICATIONS EXPAND_MORE BOLT EDIT LAPTOP HOURGLASS`, and
the weather set `SUNNY CLEAR_NIGHT PARTLY_CLOUDY_DAY PARTLY_CLOUDY_NIGHT CLOUD FOGGY RAINY RAINY_LIGHT SNOWY
THUNDERSTORM` and `GRID STRAIGHTEN TARGET TIMELAPSE COFFEE LOCATION REFRESH LOCK TROPHY CENTER_FOCUS`, and `SKIP_NEXT
SKIP_PREVIOUS VOLUME_UP VOLUME_DOWN KEYBOARD TERMINAL DEVICES OPEN_IN_NEW MUSIC_NOTE SCREENSHOT_MONITOR`, and
`LAPTOP_OFF`, and `CHEVRON_LEFT` and `UNDO BACKSPACE`, and
`WATCH`, and `LIGHTBULB`, and the home's and the files' `SCHEDULE HOME FOLDER DESCRIPTION SD_CARD OUTLET THERMOSTAT DOOR
BLINDS MOTION WATER_DROP HUB BAR_CHART LANGUAGE`.
New ones are generated from Material Symbols by `tools/gen-icons.py`.

A list item's draw callback gets its own coordinates `(0, 0)…(w, h)` through `f` (which carries the item's chord
scale) and `pressed`. Item i = 0 is usually the ListHeader (`h FIG_LIST_HEADER_H` (92), `w FIG_LIST_HEADER_W` (320), `r0 0`). A pressed state layer is the
content colour at 10 % over the container (`fig_rrect(…, on, a * FIG_STATE_PRESSED)`).

Gotchas:

- An AlertDialog closes itself after `.on_confirm` or `.on_dismiss` returns, unless the callback opened another alert
  or a ConfirmationDialog (`fig_confirm_show` replaces it). A tap on the content (`.on_content_tap`) leaves it open.
- `fig_alert_open` copies the struct and its `.title` and `.text` (up to 191 and 447 bytes): any buffer will do.
  `fig_notify` and `fig_confirm_show` copy theirs too.
- A list lays out its items at `fig_list_reset`: call it again when the number of rows or a row's height changes.
  At most `FIG_LIST_MAX` (48) items.
- Rebuild rows only when something they show changes (a version counter, the minute), not every frame.
- Draw and hit-test from the same numbers (one function or macro for a control's box), so they can't drift.
- `fig_text` doesn't wrap or cut: for text that varies, use `fig_text_layer` with a width and `max_lines`.
- The C6 has no FPU, and the S3's is single precision: `float` and `sinf/sqrtf/ceilf`, never `double` (fig_now() is one:
  subtract first, then convert).

## The pill slider (`fig_pill.h`)

design/round-shell/slider.md describes the family in full. It is one shape family. A capsule, or the disc (a capsule with equal sides), is cut by a domed edge into two segments with a gap:
the fill and the rest. On the disc the fill is an EdgeButton grown: at 112 px tall it is the Small button. The value rides
the edge in the rest, ahead of the finger, and hops into the fill when the rest runs out; the icon stays at the fill's root.

**A slider's drag axis is perpendicular to the way its surface leaves.** A page pushed from content leaves sideways, so a
full-screen slider is vertical and a swipe right is still back: never put a disc or a half on a `FIG_SWIPE_CONTENT` screen
(an error at run time). A list row is horizontal, and keeps its drags with `.swipe_claim`.

| Size | Vertical | Horizontal | Use |
| --- | --- | --- | --- |
| `FIG_PILL_S` | 64 × 216 | 236 × 64 | inline; its target grows to 96 px |
| `FIG_PILL_M` | 104 × 268 | 414 × 104 | a list row |
| `FIG_PILL_L` | 150 × 300 | | beside content |
| `FIG_PILL_HALF_L`, `_HALF_R` | 214 wide, full height | | two sliders on a page |
| `FIG_PILL_DISC` | 454 × 454 | | a whole page |

```c
static float level = 0.6f;                 // 0…1, yours; change it and the pill follows
static fig_pill_t P;
static void fmt(float v, char *o, int n) { snprintf(o, n, "%d", (int)(v * 100 + 0.5f)); }
static void changed(float v, bool done, void *ctx) { apply(v); if (done) save(v); }   // each step; done: on release
static void enter(void)
{
    P = (fig_pill_t){ .axis = FIG_PILL_V, .size = FIG_PILL_DISC, .value = &level, .icon = FIG_ICON_VOLUME,
                      .icon_off = FIG_ICON_VOLUME_OFF, .format = fmt, .changed = changed };
    fig_pill_init(&P);
}
static void step(float dt) { fig_pill_step(&P, dt); }
static void still(const fig_xf_t *f, float a) { }                       // .draw must exist; nothing here changes
static void moving(const fig_xf_t *f, float a) { fig_pill_draw(f, a, &P); }
static bool box(int b[4]) { return fig_pill_moving_box(&P, b); }        // only the band around the edge is sent
static void press(float x, float y, bool d) { fig_pill_press(&P, x, y, d); }
static void tap(float x, float y) { fig_pill_tap(&P, x, y); }
static bool drag(int p, int axis, float dx, float dy, float v) { return fig_pill_drag(&P, p, axis, dx, dy, v); }
static const fig_screen_t PAGE = { .enter = enter, .step = step, .draw = still, .draw_moving = moving, .moving_box = box,
                                   .press = press, .tap = tap, .drag = drag };
```

- **Stops**: `.stops` (each 0…1) and `.n`. The fill stays on the finger while dragged, the value steps under it and clicks at each
  stop, and on release the fill springs to the stop. Stops under 24 px apart are an error at run time.
- **A tap** sets the value on S, M and L. On a disc or a half it moves one stop (or 1/16) toward the finger, and a tap in the
  first 300 ms does nothing: a slider that fills the screen must not jump on a stray touch. `.tap_sets` makes it set
  instead, when a stray touch costs nothing.
- **The ends** close: the edge moves continuously to 0, where the fill is gone, and to 1, where the rest is. `.no_fold` keeps both at their least.
- **Over an EdgeButton**: `.floor` (the y of the fill's root), `.tonal` (the EdgeButton stays the brightest thing), `.center_value`.
  `.nub` and `.nub_hi` set the least of the fill and of the rest, `.value_role` the type.
- **A row in a list**: the item draws nothing and keeps its `f`; `draw_moving` draws the pill through that `f`, so only its
  band is sent; press, tap and `fig_pill_swipe_claim` work in screen px. `sys/settings_app.c`, Display.
- **Two on a page**: a light's brightness and white (`hub/control.c`; the box is the union of the two). They
  read apart in one family: `.tone = FIG_PILL_TONE_QUIET` (a light grey) and `_NEUTRAL` (the primary), both on a grey rest, so two sliders side by side don't clash in hue. `_INFO`, `_WARNING`, `_SUCCESS` take a semantic hue each, for when the colour means something (fill, rest and ink from that role; also on the rim slider and `fig_split`).
- **Colours**: the fill is `primary` with `onPrimary` (`.tonal`: `primaryContainer`, `onPrimaryContainer`); the rest is the role
  `pillRest` with `onPillRest`: the scheme's grey (a vivid scheme: a dark tone of the hue opposite the seed's).

The rim slider is the same split on a circle (`fig_rim_slider_t`: `.r`, `.width`, `.a0`, `.a1` in degrees clockwise from 12
o'clock, `.dot`, `.gap`, `.value`, `.changed`; `_init`, `_step`, `_draw`, `_press`, `_tap`, `_drag`, `_hit`, `_moving_box`). A drag round
it is relative, a tap sets. Give it `.swipe_claim` with `fig_rim_slider_hit`.

`fig_split(f, a, &(fig_split_t){ .edge = 276, .from = FIG_SPLIT_TOP, .draw_card = card })` is a card in the fill's shape over
black, running to 6 px from the glass: its shapes are clipped to it, text isn't, and text on art needs its own scrim. Below
it, inside the chord, nothing in the last 50 px but an EdgeButton or a rim slider. The top bar sits on the card, unchanged.

There is no ✕ on a slider, and no top row: back is the swipe. The golden tour of the whole family is
`tools/host/scenarios/p6-pills.scn`, on host-only fixture screens (`tools/host/src/fixture_pills.c`).

## The circular controls (`fig_circular.h`)

figOS has eight controls made for the round glass, which
design/round-shell/circular/circular.md describes. `fig_circular.h` and its code are the source of their geometry,
colours, springs and gestures. Each is used like the pill slider: set its fields, `_init` on enter, `_step` in step, `_draw` in
`.draw_moving` with `_moving_box` as the screen's `.moving_box` (only what moves is sent), and forward `_press`, `_tap`,
`_drag`; `_claim` is the screen's `.swipe_claim` where a horizontal drag is the control's. Angles are degrees, 0 at 12
o'clock, clockwise. A click a detent (at most one every 40 ms); the finger drives the value 1:1; release springs to the
detent; a flick projects with Android's fling. The value is yours (a pointer): change it and the control follows.

| Control | What it is | Used by |
| --- | --- | --- |
| `fig_carousel_t` (carousel) | a big circle on the glass's centre (`.cy` 233), its neighbours smaller and dimmed past the glass; drag sideways (`.swipe_claim` claims only its row), a tap on a side brings it in, on the middle `.picked`; the name above changes in place; the items are yours (`.draw_item`), so the carousel gives the motion and the app gives the look | none now |
| `fig_dot_dial_t` (dot dial) | just a dot on an invisible circle (r 160), grabbed anywhere on the band (r 104…200) and turned, relative to the grab; a hairline while held; `.disc_r` and `FIG_FIELD_DOT` for a black disc in an orange field | none now |
| `fig_wheels_t` (twin wheels) | two wheels turning inside the glass, the box a lens (rows cut by its edge, big inside, small outside); the next value below the current one (values increase downward; a drag up brings larger ones in from below); vertical drags, one wheel a half; `.link` drives one from the other; `FIG_FIELD_LIGHT` for a light page | Settings › Date & time |
| `fig_mode_dial_t` (mode dial) | buttons on a turning dial with no ticks, the one at 12 o'clock opened into a capsule with its name, the middle says what it does; turning only chooses (the screen's EdgeButton applies) | none now |
| `fig_thermo_t` (thermostat) | the value with the last one ghosted behind it, a tick ruler on a big arc under one red indicator, a flat kidney-shaped knob; drag sideways, a tap on a half is one step; on `FIG_FIELD_HEAT` | a thermostat's page (`hub/control.c`) |
| `fig_ring_t` (completing ring) | a thick ring, the filled part one flat piece with round ends, full width at every value (at 0 its round end alone at 12); the centre a button that moves to the next parameter (`.params`, 1…4); on `FIG_FIELD_RING` | none now |
| `fig_slices_t` (slice chart) | a chart whose slices are sliders along their radius; the fill is the slice's own shape (the same corner radius at every value); `.total` keeps a sum | none now |
| `fig_pad_t` (cross pad) | two clean lines and one dot on a field: a picker (`.magnet`), one that springs back, or driven by the app (`fig_pad_drive`); on `FIG_FIELD_PAD` | none now |

```c
static float target = 21, was = 19.5f;
static fig_thermo_t K;
static void changed(float v, void *ctx) { send(v); }                 // on release (or a tap); *previous is updated
static void enter(void) { K = (fig_thermo_t){ .value = &target, .previous = &was, .field = FIG_FIELD_HEAT, .changed = changed }; fig_thermo_init(&K); }
static void step(float dt) { fig_thermo_step(&K, dt); }
static void still(const fig_xf_t *f, float a) { }
static void moving(const fig_xf_t *f, float a) { fig_thermo_draw(f, a, &K); }
static bool box(int b[4]) { return fig_thermo_moving_box(&K, b); }
static void press(float x, float y, bool d) { fig_thermo_press(&K, x, y, d); }
static void tap(float x, float y) { fig_thermo_tap(&K, x, y); }
static bool drag(int p, int ax, float dx, float dy, float v) { return fig_thermo_drag(&K, p, ax, dx, dy, v); }
static bool claim(float x, float y) { return fig_thermo_claim(&K, x, y); }
static const fig_screen_t MAIN = { …, .draw = still, .draw_moving = moving, .moving_box = box, .press = press, .tap = tap,
                                   .drag = drag, .swipe_claim = claim, .field = FIG_FIELD_HEAT };
```

- Text that the controls set: `fig_circ_text(st, s, f, x, y, k, colour, a)` centres a line on (x, y)
  (the baseline at y + 0.35 em) and scales it smoothly by k (a carousel item's number as it grows).
  `FIG_TYPE_NUMERAL_DISPLAY` is their numeral: 96 px, proportional figures (scale it).
- The golden tour of the controls themselves is `tools/host/scenarios/p8-circular.scn`, on
  host-only fixture screens (`tools/host/src/fixture_circular.c`).

## What the OS gives

| Service | Header | In short |
| --- | --- | --- |
| Settings | `fig_settings.h` | `fig_settings_get(&APP, key, buf, n)`, `fig_settings_set`: short strings, keys of 15 bytes at most |
| The store | `fig_store.h` | keys and values on flash in transactions that survive a power cut: `fig_store_put(&APP, key, data, n)`, `fig_store_get`, `fig_store_delete`, `fig_store_begin` … `fig_store_commit`. A value is 3,968 bytes at most. Not every frame: a commit writes flash |
| HTTPS | `fig_http.h` | `fig_http_get(url, timeout_ms, got, ctx)`, `fig_http_request`: the answer on the frame loop; `r->error` when there was none. After `FIG_ERR_TIMEOUT` the server may have acted. `fig_events_open(url, said, ctx)`, `fig_events_close()`: one server that speaks when it has something (Server-Sent Events), on a connection kept open, one at a time |
| The card | `fig_files.h` | FAT16/32: `fig_files_list`, `_read`, `_write`, `_append`, `_remove`, answers on the frame loop; `fig_card()` how it is |
| The place | `fig_place.h` | a city or coordinates: `fig_place_get(&p)`; `fig_place_chosen()`: someone has set it (without that it is a city that isn't theirs) |
| Motion | `fig_imu.h` | `fig_imu_start(&APP, hz, cutoff)`, `fig_imu_get`, `fig_imu_stop`, in the screen's axes |
| The parts | `fig_hw.h` | `fig_has(FIG_HW_RADIO)`, `_CARD`, `_SIDE_BUTTON`, `_KNOB`, `_LEDS`, `_SPEAKER`, `_BATTERY` (one is fitted now) …: a missing part is a normal state |
| Sound | `fig_audio.h` | `fig_sfx(FIG_SFX_*)`; nothing records: the board's microphones are off |

The CrowPanel's **knob** turns lists and every toolkit control by itself, and its five **lights** follow
(design/os/leds.md, `fig_leds_*`). A control of your own: `fig_rotary_offer(ctl, turn)` in its screen's `.step`.

## Words and languages (`fig_lang.h`)

The hub speaks English and Spanish (Settings › Language; English until the user picks). **The English in the code is the key**,
and `core/lang_es.c` has the Spanish of each word, in order.

```c
fig_list_header(f, a, TR("Settings"), w / 2, 32);              // a word where it is drawn
snprintf(b, n, TR("Channel %d"), ch);                          // a format: the same values, in the same order
TRC("light", "Off")                                            // one English word, two Spanish ones ("Apagada", not "Apagado")
static const char *const K[] = { TRN("Plug"), TRN("Light") };  // in a table: marked here, TR(K[i]) where it is drawn
```

- A word new or changed: its line in `lang_es.c`, then `tools/check-lang.py --fix` (it puts the table in order and says what is missing,
  left over or too long; `--new` prints the empty lines to fill). `make test` and `hom32 check` run it.
- Whole sentences, never pieces joined: another language puts them in another order. Spanish is about a quarter longer: leave
  the room, and give a buffer twice the English.
- An EdgeButton's label is 11 letters at most in both, a confirmation's 17.
- Rows built once are built again when `fig_lang_version()` changes (`fig_things_version()` moves with it).
- Logs, the console, `.name`, `.a11y` and what the user typed stay as they are.
- A day or a date: `fig__clock_date`, `_day`, `_weekday` (`sys/fig_clock.h`), never `strftime`'s names.

`h10-language.scn` plays the pages in Spanish. In a scenario: `console lang es`, or `boot set lang es` for the first screen.

## Colour, type, spacing and motion tokens

- **Colour**: `const fig_theme_t *th = fig_theme();` inside draw. The roles in `fig_theme_t` (`fig_theme.h`), all of
  them:
  - the scheme: `primary primaryDim onPrimary primaryContainer onPrimaryContainer tertiary onTertiary secondaryDim
    surfaceContainerLow surfaceContainer surfaceContainerHigh onSurface onSurfaceVariant outline outlineVariant
    onBackground error onError errorContainer onErrorContainer errorDim`;
  - for particular parts: `timeText` (TimeText, onBackground at tone 80), `track` (the scroll indicator's track),
    `pillRest onPillRest` (the pill slider's rest, below), and `seed` (the seed colour itself, an avatar's fill, and
    no role);
  - the semantic colours `success … onInfoContainer` and the seed tones `toneField … vivid`, both below.

  Background is black (draw nothing). **One colour for every screen**: the user picks
  it (Settings › Display › Colour, `sys/colour_ui.c`; lavender at first), `fig_system_seed()` is its seed, and the hub takes it
  (`.seed_now = fig_system_seed`): never give a screen a seed of its own. Look at a new screen in lavender, green and cream
  (`boot set seed 4caf50`). figOS ships schemes for the seeds 0xD97757 0xF3AE07 0x9BC2E5 0xFACD35 0xE52B3F
  0xFA674F (plus 0x8858F8, the first one, and two greys), HOM32 adds 0x4CAF50 and 0xF06292; any other seed gets the nearest by hue, so pick one of these.
  Wear's dark schemes are muted on purpose, so that only your own art (a character, a chart) carries strong colour. A
  warm seed's (red, orange, yellow) surfaces, outlines, text and primaryContainer are plain grey, because at those
  dark tones its hue read brown.
- **Vivid schemes**: `.seed = 0xFA674F | FIG_SEED_VIVID` gives the app the seed's Material TonalSpot scheme, with more
  of its hue in the containers, in place of the neutral one. Its containers
  read brown. The OS's chrome over the app (EdgeButton, top bar, blind, dialogs) takes it too.
- **Seed tones** (every scheme): `toneField toneBand toneKnob toneKnobHi toneGhost toneTick vivid`, flat tones of the
  seed's hue for shapes on black that aren't containers (the mode dial's items are `toneKnobHi`; `vivid` is the seed at
  full strength: a mark, an indicator).
- **Colour fields** (`fig_theme.h`): a screen built on one flat colour asks for it:
  `.field = FIG_FIELD_HEAT` (the thermostat's yellow), `_DOT` (the dot dial's orange round a black disc), `_RING` (the
  completing ring's warm grey), `_PAD` (the cross pad's cream), `_LIGHT` (the twin wheels' light page). The OS fills the glass with it under the screen's `.draw` (through its transform) and
  draws its top bar's capsule in the field's `bar` and `barInk`. Its tones, inside draw: `const fig_field_t *F =
  fig_field(FIG_FIELD_PAD);` (`field band lower knob knobHi ghost tick vivid disc boxFill`, the roles as they read on
  it, `bar barInk status`); `fig_field(FIG_FIELD_NONE)` is the theme and its seed's tones. figOS defines these values
  in `circ.c`, and sends them so the panel's RGB565 dither lands on them. Rule 1 still holds: colours come only from
  `fig_theme()` and `fig_field()`. A light field costs AMOLED power black doesn't: keep it to screens whose look depends
  on it.
- **Semantic colours** (the same in every scheme): `success onSuccess successContainer onSuccessContainer`
  (a Material green: level, done, connected), `warning onWarning warningContainer onWarningContainer` (low, soon),
  `info onInfo infoContainer onInfoContainer` (a neutral notice). Use them outside your seed's
  scheme when the colour means something; not as decoration. Material tones
  on dark: the colour at tone 80, content on it at 20, its container at 30, content on the container at 90.
- **Type**: `FIG_TYPE_DISPLAY_* FIG_TYPE_TITLE_* FIG_TYPE_LABEL_* FIG_TYPE_BODY_* FIG_TYPE_NUMERAL_*` (`fig_text.h`;
  `FIG_TYPE_NUMERAL_DISPLAY`: the circular controls' proportional numeral, 96 px). Buttons use
  LABEL_MEDIUM / LABEL_SMALL; big numbers NUMERAL_LARGE.
- **Spacing**: `FIG_SPACE_XXS…XXL` (4, 8, 12, 16, 24, 32, 48 px: Material's 4 dp scale) and container padding
  `FIG_PAD_CHIP` (8), `FIG_PAD_BUTTON` (16), `FIG_PAD_SCREEN` (24) in `fig_theme.h`; no spacing literals. Text in a
  container: `fig_text_fit(roles, n, s, w, h, pad_x, pad_y)` picks the largest role that keeps the padding clear (width
  by advance, height by cap height), and `fig_text_mid(st, s, f, cx, cy, colour, a)` centres it optically by its cap
  height.
- **Shape and size** (`fig_theme.h`; the values are the ones the toolkit draws with, on Wear's scale in
  design/round-shell/wear-m3-spec.md §7.5):
  - corner radius: `FIG_RADIUS_S` (16), `FIG_RADIUS_M` (36: a card), `FIG_RADIUS_L` (52: a button row, a list item's
    `r0`), `FIG_RADIUS_FULL(h)` (half the height: a stadium or a circle);
  - stroke width, multiplied by `f->k` when drawn through `f`: `FIG_STROKE_HAIRLINE` (2: a divider),
    `FIG_STROKE_MARK` (4: ticks, a small ring round an icon), `FIG_STROKE_TRACK` (8: a thin ring at the rim),
    `FIG_STROKE_INDICATOR` (12: the scroll and level indicators), `FIG_STROKE_RING` (16: a progress ring),
    `FIG_STROKE_RING_L` (24: a large progress ring); `fig_divider(f, a, x, y, w)` draws a hairline in outlineVariant
    at 60 %;
  - icon size: `FIG_ICON_SIZE_S` (24), `FIG_ICON_SIZE_M` (36), `FIG_ICON_SIZE_L` (48), `FIG_ICON_SIZE_XL` (64);
  - state layers: `FIG_STATE_PRESSED` (0.10: the content colour over the container while a finger is down),
    `FIG_STATE_DISABLED` (0.38: content that can't be used now);
  - `FIG_TARGET_MIN` (96): the smallest touch target, across and down;
  - lists (`fig_list.h`): `FIG_ROW_W` (414), `FIG_LIST_HEADER_W` (320), `FIG_LIST_HEADER_H` (92), and
    `fig_list_reset(L, FIG_LIST_PAD_TOP, FIG_LIST_PAD_BOTTOM, atEnd)` (62 and 48);
  - colour helpers (`fig_gfx.h`): `fig_color_mix(a, b, t)` blends two roles (a at 0, b at 1);
    `fig_color_dim(c, k)` takes a role toward black and keeps it opaque;
  - `FIG_PI` (`fig_gfx.h`) for angles, `FIG_REF_C` (233) for the middle of the glass.

  The lint warns on a number in these places (What hom32 check refuses, above). A number that places something on the
  glass (a hero's y, a ring's radius) stays a number.
- **Motion**: `fig_spring_t` with `fig_spring_init(&s, value, SPEC, threshold)`, `fig_spring_to`, `fig_spring_step(&s, dt)` in step;
  read `s.value` in draw. SPEC: `FIG_SPRING_WEAR_EXPRESSIVE_{FAST,DEFAULT,SLOW}_SPATIAL` (position, size: they overshoot a
  little), `FIG_SPRING_WEAR_STANDARD_*_SPATIAL` (no overshoot), `FIG_SPRING_WEAR_{FAST,DEFAULT,SLOW}_EFFECTS` (fades, colour).
  Screen transitions are the OS's.
- **Sound**: `fig_sfx(FIG_SFX_CLICK)` on every tap that does something; `FIG_SFX_SUCCESS/FAILURE/START/NOTIFY`;
  `FIG_SFX_ALARM` (a rising chime) and `fig_sfx_gain(kind, 0.25…2.5)` for a sound that escalates: there is no vibration
  motor, so an alarm repeats louder until the user acts (`hub/hub.c`, water and smoke).

## Geometry

Screens are written in a 466 × 466 reference space on every board; the middle is (233, 233) (`FIG_REF_C`), 2 px a dp. The C6's
square 480 px draws it scaled by 480 / 466, and touches come back in it. The square glass shows all of it but its rounded
corners; keep a screen's own layout inside the circle, and the toolkit's rim (the top bar, indicators, the EdgeButton)
follows the glass by itself (`ui/glass.c`). List items are `FIG_ROW_W` (414) wide; content starts below TimeText (y ≥ 62);
touch targets are 96 px or more (`FIG_TARGET_MIN`). `FIG_W`/`FIG_H` are the panel's pixels.

## Rules

`hom32 check` enforces the ones marked ✓ (from its lint of `hub/`, or from running the scenarios).

1. ✓ Colours only from `fig_theme()` or `fig_field()`; text only in `FIG_TYPE_*` roles; nothing that blocks
   (`vTaskDelay`, tasks, semaphores, sleeps); no raw frame, panel or `gfx_text*` calls.
2. ✓ An EdgeButton's label is 11 characters at most; a button at the bottom of the screen is an EdgeButton.
3. ✓ The top bar's pattern: one blind button, statuses without icons, nothing in it pushes a page, two rows or more.
4. ✓ Layout at rest: no text cut by the glass, targets of 96 px, no text under the top bar or over other text, a list's
   last row reachable, nothing drawn outside the box the OS gave. A failure writes `layout-CHECK-N.png`.
5. ✓ Colour on the glass: no grey with a tint, no dither cast.
6. ✓ Screens and dialogs change only on the frame loop. A console command runs on another task: it sets a flag, and the
   frame acts on it.
7. ✓ A screen standing still sends nothing: change what you draw only when what it shows changes. What moves on its own
   goes in `.draw_moving` with its box. `draw` depends on state alone, and may run twice in a frame.
8. ✓ The panel equals a full redraw in every frame.
9. ✓ Smooth by the cost model: at most 10 % of the hub's frames over two refreshes, no frame over 100 ms (the C6's
   profile has its own numbers). They depend on the computer: `FIGOS_HOST_TIMING=warn` (what `check` uses) prints them as
   warnings, `strict` fails. The board is the real judge.
10. ✓ No `ESP_LOGE` in a normal run, no failed allocation. The simulator has as much memory as the board.
11. ✓ The OS's static RAM stays under its budget (`make test`, `tools/static-ram.py`).
12. Motion from the `FIG_SPRING_WEAR_*` specs, `float` maths (`sinf`, not `sin`), no `printf` (the lint warns).
13. Goldens are updated only for intended changes, after looking at them (`cd tools/host && make update-goldens`).

A design call that a check finds goes in `tools/host/allow.txt`, with its reason.

## Scenarios and commands

One command a line, `#` comments. The same words go to `bin/hom32 dev` (a running simulator); those marked **B** also to the
board (`--target board`).

| Command | |
| --- | --- |
| `open home`, `home`, `push settings` … **B** (not `push`) | the devices / the watch face / a system screen (`push` in scenarios) |
| `tap X Y [S]`, `hold X Y [S]`, `drag X0 Y0 X1 Y1 S`, `down X Y`, `move X Y`, `up` **B** | a finger |
| `touch WORDS`, `find WORDS` | scrolls the list on screen until a target with those words shows, and taps it / only scrolls |
| `type TEXT` | types on the keyboard on screen |
| `swipe up\|down\|left\|right\|back`, `press top\|bottom\|side`, `button top\|bottom press\|hold\|double\|down\|up` **B** | |
| `wait S`, `frames N` | let it run |
| `shot NAME` **B**, `film NAME N [EVERY]`, `record DIR`, `record stop` | pictures |
| `zb add KIND [NAME]` | a made-up Zigbee device that wants to join: `bulb white plug strip blinds trv climate door motion leak smoke aqara odd`, for a driver `tenths valve dimmer curtain own`, and real ones as they describe themselves: `snzb02 snzb04 nous` |
| `zb say NAME WHAT V`, `zb press NAME` | it reports a value (`level`, `temp`, `humidity`, `alarm`, `motion`, a data point `dp3` …) / its own button; `energy N` only sets a meter's counter, in its own units: the hub reads it |
| `zb place NAME ROOM\|CALLED` | puts it in a room and names it, as the user would (`zb place lamp Living room\|Floor lamp`) |
| `zb mute\|unmute\|leave\|again NAME`, `zb quick on`, `zb fail`, `zb restart`, `zb fuzz N [SEED]` | no power / back / it leaves / it was reset / no waiting while pairing / the radio doesn't start / a power cut / N frames made of chance |
| `zb asks NAME time`, `expect device NAME clock 0` | a Tuya device asks what time it is; what it was told is right |
| `expect device NAME WHAT V` | what the made-up device was last told |
| `radio net CHANNEL KIND PAN RSSI [NAME\|-] [join]`, `radio noise CHANNEL DBM` | what a scan finds |
| `expect screen NAME`, `text WORDS`, `no-text WORDS`, `target WORDS`, `dialog`, `no-dialog`, `still`, `sent WORDS` (in the body of a request), `setting KEY VALUE` (`home/KEY`: the hub's), `brightness PCT`, `edge`, `no-edge` (the yellow edge, now) | what must be true now. One after each tap that opens something: a missed tap then fails the run |
| `set KEY VALUE`, `set home/KEY VALUE`, `console CMD ARGS` | a setting, the hub's, a console command |
| `boot set KEY VALUE` | a setting as it was kept before the start (the others of `boot`: how the last run ended) |
| `console history sim HOURS` | measurements made up for the devices there are, up to now |
| `console wifi sim up\|joining\|wrong-password\|not-found\|lost` | the network |
| `card FOLDER`, `card out`, `battery N [charging]\|out`, `tilt G`, `accel X Y Z`, `knob +N\|press`, `leds` | the board's inputs |
| `http reply MATCH STATUS FILE\|-`, `http fail MATCH`, `http offline on\|off` | the HTTPS client's answers |
| `http say EVENT DATA`, `http cut` | what a server that is listened to says; its connection ends |
| `alloc fail internal\|psram\|any N`, `frame-ms N`, `finger on\|off`, `seed N` | faults and a slower loop |
| `info` **B**, `log N` **B**, `budgets` | the screen on top, the last log lines, the budgets so far (`dev` only) |

Scenario runs use a fake clock, so `wait 300` takes a few seconds. [tools/host/README.md](tools/host/README.md) has the
rest.

## The board

```bash
. ~/esp/esp-idf/export.sh                    # ESP-IDF 5.5.2
bin/hom32-board flash                        # build and flash for the board on USB; --board ID to choose
bin/hom32-board wifi                         # the network over USB (Improv; the password is asked, not shown)
bin/hom32-board shot out.png                 # what was sent to the panel
bin/hom32-board log 40                       # the last log lines
FIGOS_BOARD=waveshare-c6-amoled-2.16 idf.py -B build-waveshare-c6-amoled build      # by hand
```

The console (`bin/hom32 dev --target board console CMD`): `zb` (the network and its devices), `zb open [S]`, `zb close`, `driver` (those installed), `driver watch` (what every device says), `history` (what is kept), `weather`, `link`,
`heap`, `info`, `wifi`, `radio`, `gfxprof` (where drawing's time goes), `power`, `store`, `boot`, `logs [N]`, `imu`, `card`,
`tone`, `time`, `lang en\|es`, `safe`, `reset network|appdata|factory`, `crash …` (tests).

**The memory is one pool** of about 200 KB free at the start, 150 with the network up. `MALLOC_CAP_SPIRAM` in a call means
"a big buffer": on the C6 it comes from that pool (`core/nopsram.h`). `heap` lists the largest blocks. design/os/esp32-c6.md has
the measurements.

**Crashes, safe mode, resets**: docs/recovery.md. A crash inside the hub twice without an hour between turns the hub off
until Settings › System turns it back on; four faulty boots in a row start safe mode. The network and its devices stay.

## Sensors

Apps see every sensor in the **screen's** frame, never the chip's: the IMU (`fig_imu.h`) reports x toward 3 o'clock,
y toward 12, z out of the glass, in g, on every board. A tilt toward 12 o'clock is +y. The OS maps the chip to the screen per board: the default in `core/imu.c`, recorded in the board's device
profile (`tools/figos/profiles/*.json`, `"imu"`), checked against each other by `make test` (`tools/check-sensors.py`).
Don't remap axes in a screen. Setting `imu.axes` (e.g. `-y+x+z`) overrides the mapping for a board being brought up.

Each sensor has an entry in the profile (`"imu"`, `"rtc"`, `"pmu"`, `"speaker"`, `"touch"`): what the OS
reads from it, its constants, and `"verified"` (what was checked on the board and how, or "not verified" and what would
verify it). `tools/check-sensors.py` checks every value that has a constant in the firmware (addresses, the IMU axes,
the tz default and SNTP servers, the low-battery level, the audio format, gain and default volume, the touch
mirroring; the codec and touch addresses and the PA pin once `managed_components/` exists). Change one side, change
the other.

New board bring-up (the console's commands go through `bin/hom32 dev --target board console CMD`, their output in
`… log N`; record each result in the profile's `"verified"` with the date, and run `make test`):

- **IMU**: `imu` prints the reading in screen axes. Lying face up z reads +1 g; standing on its 6 o'clock edge y reads +1 g;
  on its 9 o'clock edge x reads +1 g. If not, fix the mapping in imu.c and the profile.
- **Touch**: `trace on`, then a finger near 12 o'clock and near 3 o'clock: the `@T` lines in the log must read y near
  0, then x near 465 (else fix `touch_flags` in board.c: swap/mirror). `in tap`/`drag` bypass the chip: they don't verify it.
- **PMU / battery**: the boot log has no "no AXP2101"; Settings › Battery with a battery fitted, cable in and out: the
  percent, On USB power / On battery, Charging / Not charging. No battery or no PMU reads -1, and nothing on screen speaks of one.
- **RTC**: the C6 has one and it keeps the time; the S3 boards get it from SNTP or the computer (sys/clock.c,
  design/os/time-setting.md; console `time`, `rtc`).
- **Speaker**: `tone` (also played at every boot) must be heard at volume 7 and 10 and not at 0 (quick settings).
