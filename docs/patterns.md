# Patterns

The rules for putting [components](components.md) together into the hub's screens: how a page is laid out, how it moves, and
what it shows when there is nothing to show, while it waits, and when something goes wrong. They came with figOS, and the
hub follows them. [AGENTS.md](../AGENTS.md) is the API reference. **Do** and **Don't** lines are the short form.

## Contents

[How the hub is laid out](#how-the-hub-is-laid-out) ·
[Navigation and back](#navigation-and-back) ·
[Lists](#lists) ·
[The bottom action](#the-bottom-action) ·
[Dialog, confirmation, notification or toast](#dialog-confirmation-notification-or-toast) ·
[Destructive actions](#destructive-actions) ·
[Empty states](#empty-states) ·
[Loading](#loading) ·
[Errors, offline and stale data](#errors-offline-and-stale-data) ·
[Work that outlives its screen](#work-that-outlives-its-screen) ·
[Sound](#sound) ·
[Colour](#colour) ·
[Motion](#motion) ·
[Text](#text) ·
[Counts and progress](#counts-and-progress)

## How the hub is laid out

- **One screen over the face: the devices.** The face and the buttons all lead there, as they come.
- **Pages are pushed from the content.** A row or a button pushes the next page with `FIG_ENTER_PUSH`, and the page leaves
  with a swipe right. The top bar never pushes a page.
- **One blind.** The top bar's button is the room shown, and its blind the rooms. Settings is a row at the end of the
  devices, and what adds a device is the list's bottom button.
- **A tap does the likeliest thing**: it switches what switches, and opens the value of what has only a value. The rest
  (brightness, name, room, Remove) is on the device's page, which holding the row opens. The list says so at its end.
- **What concerns the network** is in Settings › Zigbee, away from the devices.

**Don't:** a "⋯" button, a second capsule in the top bar, a gear in a corner.

design/round-shell/top-bar-pattern.md is the binding pattern of the bar.

## Navigation and back

- **Back is the OS's.** A swipe right from the left edge band (32 px in from the round edge) is always back. Under
  `FIG_SWIPE_BACK`, the default, a swipe right anywhere is back. There is no back button on any screen.
- **Use `FIG_SWIPE_CONTENT` only when the content moves sideways**: a pager, a map, a game board you swipe. The left edge
  band stays back there.
- **A horizontal control on a back screen claims only its own area** with `.swipe_claim` (a pill in a row, the carousel,
  the thermostat).
- **When a pushed page finishes its job, go back.** A room picked goes back to the device; a device removed goes back to the
  list; the keyboard goes back once its text was taken.
- **The top button is a screen's only while it is on top.** Take it with `.top_press` for the one quick action (a light's
  page switches the light), and return true only when you used it. Returning false lets the OS go to the face.
- **A tap that opens something grows it out of what was tapped.** Call `fig_nav_open_from(x, y, r)` before the push
  (a tile's tap, a carousel's middle).

**Don't:** a ✕ or a "‹" in the corner, a page pushed from the top bar, a screen that catches the swipe right to keep the
user in.

Reference: design/round-shell/nav-model.md, section 10.

## Lists

- **Every vertical list is a `fig_list_t`.** It gives the chord scaling, the fling, the scroll indicator, ScrollAway,
  the knob and the LEDs.
- **Item 0 is the ListHeader**: `FIG_LIST_HEADER_W` × `FIG_LIST_HEADER_H`, `r0` 0. Rows are `FIG_ROW_W` wide with
  `r0 = FIG_RADIUS_L`, and their height is `fig_button_height(&b, FIG_ROW_W)`. Reset with `FIG_LIST_PAD_TOP` and
  `FIG_LIST_PAD_BOTTOM`.
- **A row is one target.** The whole row takes the tap and the pressed layer. Two controls in one row are not allowed.
- **Only targets light up.** In `.press`, set `L->pressed = -1` when the item under the finger is a header, a
  sub-header or a fact.
- **Radio rows**: the selected row is `FIG_BTN_TONAL` with `FIG_TRAIL_RADIO_ON`, the rest `FIG_BTN_CONTAINER` with
  `FIG_TRAIL_RADIO_OFF`.
- **The list's action is its footer** (`fig_list_footer`). The footer is the screen's EdgeButton, so the screen has no
  `.edge_action` as well.
- **Rebuild rows when what they show changes.** Keep a version counter and compare it in `.step`. Call `fig_list_reset`
  only when the number of rows or a row's height changes.
- **At most 48 items** (`FIG_LIST_MAX`): 40 things and what surrounds them.
- **Its memory comes and goes with the page**: `hub_rows_new` as it opens, `hub_rows_sweep` once it has left.

Reference: `hub/rows.c`, `hub/hub.c`.

## The bottom action

- **A screen has at most one bottom action, and it is the EdgeButton.** Use, in this order: the screen's
  `.edge_action` and `.edge_tap`; a list's `fig_list_footer`; `fig_edge_button` by hand only for what those can't do.
- **Its label is one or two words, 11 characters at most.** Pick icon, label or both, and keep that form in every
  state.
- **No action now means no button.** `.edge_action` returns NULL. There is no disabled EdgeButton.
- **Filled for the action that moves the user forward** (Add device, Connect). **Tonal** for a quieter one (Stop), or when
  something brighter on screen is the action.
- **The fix for a problem screen is its EdgeButton** ("Try again" when the radio didn't start).

**Don't:** a wide pill or rectangle whose bottom reaches the last 50 px of the screen. `hom32 check` fails it.

Reference: `hub/pair.c`, `sys/keyboard.c`.

## Dialog, confirmation, notification or toast

Pick by what the user needs to do with the message.

| The user needs to | Use | Example |
| --- | --- | --- |
| answer before something happens | AlertDialog with confirm and dismiss | "Remove Lamp?", "Start over?" |
| know now, whatever is on screen | AlertDialog over it, with a sound until it is answered | "Water leak" |
| pick one of three or more answers | AlertDialog with its own buttons | the power menu |
| see that the action they just took worked or failed | `fig_confirm_show(true/false, …)` | "Removed", "Not removed", "Connected" |
| learn of an event while not looking at it | `fig_notify` | |
| do something about it, today or tomorrow | `fig__note_important`: silent, and the glass's edge in yellow until it's looked at | "Low battery" |
| see a lasting state at a glance | the row itself | "Not answering" |

- **An AlertDialog closes itself** after `.on_confirm` or `.on_dismiss` returns, unless the callback opened another
  dialog. A callback that shows a ConfirmationDialog replaces the alert.
- **A ConfirmationDialog's text is 31 bytes at most** and stays 4 s. Use it right after the user's tap, never for an
  event they didn't cause.
- **Notify only when the user isn't looking.** When the screen that shows the event is on top, show the result there
  (a ConfirmationDialog, the screen changing) and don't notify.
- **There is no toast** in the toolkit. A row's words say what a tap came to.

Reference: `hub/device.c`, `hub/pair.c`, `hub/hub.c`, `sys/power.c`.

## Destructive actions

- **Ask first when it can't be brought back**: a device removed, a network forgotten. Use an AlertDialog whose title is the
  question and whose text says what will be lost ("Every device leaves and has to be paired again. The hub restarts.").
- **Skip the question when nothing is lost.** Lights off turns them off at once.
- **Never repeat an action on your own** when its outcome is unknown. The device is read again and the row says what is true.

**Do:** the question as the title, the loss in the text, ✓ as the destructive answer.
**Don't:** delete anything with no question.

Reference: `hub/device.c`, `hub/pair.c`, `sys/recovery_ui.c` (the factory reset asks twice).

## Empty states

- **Say what is missing, and have what ends it on the same screen**: "No devices yet" over Settings and the button "Add device".
- **A list with no records keeps its other rows.** The empty message is a row, so Settings stays where it is.
- **A part the board doesn't have is said as such** ("This board has no radio for devices."), with no button that can't work.
- **A complication with nothing to show returns `FIG_COMP_EMPTY`**, and the slot disappears; one that waits for its value "--".

**Don't:** sample data, placeholder rows, or a blank screen.

Reference: `hub/hub.c`, `hub/pair.c`.

## Loading

- **Every wait says what it waits for**, in words ("Making the network", "Looking for the quietest channel", "Setting up, 40 %",
  "Looking for networks"), never "Loading".
- **With a known end, show it**: the pairing page counts down.
- **With none and nothing else on screen**, the loading indicator (`fig_loading.h`,
  [components.md](components.md#loading-indicator)) as the screen's moving part (`.draw_moving` and a `.moving_box` from
  `fig_loading_box`), so only its box is sent.
- **Never block.** Start the request, return, and redraw when the answer comes.

Reference: `hub/pair.c`, `sys/wifi_ui.c`.

## Errors, offline and stale data

- **A tap shows its result at once, and the truth follows.** `fig_thing_set` changes the row now; the device's own report, or
  its silence, says what came of it.
- **A device that doesn't answer keeps its row**, says "Not answering" in the error colour, and loses its switch. It is asked
  again by itself, and at once when its page opens.
- **A value nobody has confirmed since a restart is shown as it was** and read again; a complication sets `valid_until`, and the
  face shows "--" past it.
- **Name the cause in plain words, then what to do**: "It stopped answering. Try nearer.", "Wrong password", "The radio didn't
  start."
- **A failure keeps what the user typed or named.**

Reference: `hub/zigbee.c`, `core/things.c`, `sys/wifi_ui.c`.

## Work that outlives its screen

- **Keep the state and the time it ends**, and look at `fig_now()` in `on_frame`, which runs whatever screen shows.
- **Ask to be woken** with `fig_wake_at(&HUB_APP, t)`, so `on_frame` runs then with the screen off.
- **Keep the screen on only while needed**, with the condition every frame (`fig__hub_keep_on`: while devices are let in).
- **What needs the user now** turns the screen on, says it in a dialog, and repeats its sound louder with `fig_sfx_gain` until it
  is answered: the board has no vibration motor.

Reference: `hub/zigbee.c` (`zb_frame`), `hub/hub.c` (the alarm).

## Sound

- **Every tap that does something makes `FIG_SFX_CLICK` once.** A tap that does nothing is silent.
- **The OS makes the click** for the screen's `.edge_tap`, blind rows and the blind's handle, `fig_sheet_open` and
  `fig_sheet_tap`, the circular controls' detents and the pill's stops. Don't add another click there.
- **The screen makes the click** for list rows and the list footer (`fig_list_hit`), its own drawn controls, a tile's
  `.tap` and `.on_button`, and the top button when it takes it.
- **Outcome sounds**: `FIG_SFX_SUCCESS` when something worked or finished, `FIG_SFX_FAILURE` when it didn't,
  `FIG_SFX_START` when something starts. Play them in the callback, since dialogs make no sound of their own.
- `FIG_SFX_NOTIFY` is the OS's for a notification. `FIG_SFX_ALARM` with
  `fig_sfx_gain` is for something that ended and needs the user.

Reference: `hub/hub.c`.

## Colour

- **Every screen has the same colour, the user's** (Settings › Display › Colour: lavender, blue, green, cream, peach or pink).
  `HUB_APP` takes it with `.seed_now = fig_system_seed`; no screen has a seed of its own.
- **Don't use `FIG_SEED_VIVID`**: its containers read brown.
- **Colours only from `fig_theme()` and `fig_field()`.** The background is black. Draw nothing for it.
- **Semantic colours only when the colour means something**: `error` for what doesn't answer, water and smoke; `warning` for
  something the user must fix; `success` for done; `info` for a neutral notice. Never as decoration.
- **A colour field only where the look depends on it**: a thermostat's page (`FIG_FIELD_HEAT`). A light field costs AMOLED power
  that black doesn't.
- **Two sliders side by side** use `FIG_PILL_TONE_NEUTRAL` and `_QUIET`, so they differ in lightness and keep one hue.

Reference: `hub/control.c`.

## Motion

Pick the spring by what moves. Screen transitions are the OS's.

| What moves | Spring | Used by |
| --- | --- | --- |
| A thing coming into place or settling after a finger lets go: a blind opening, a value springing to its detent, a card sliding in | `FIG_SPRING_WEAR_EXPRESSIVE_DEFAULT_SPATIAL` | the blind, the pill, every circular control, notifications |
| A small part following the finger closely, or a nudge: a handle, a squash | `FIG_SPRING_WEAR_EXPRESSIVE_FAST_SPATIAL` | the pill's edge |
| A long projected travel after a flick | `FIG_SPRING_WEAR_EXPRESSIVE_SLOW_SPATIAL` | the circular controls' long moves |
| A thing leaving or closing, a page snapping, text and layout that must not bounce | `FIG_SPRING_WEAR_STANDARD_DEFAULT_SPATIAL` (`_FAST_`, `_SLOW_` for shorter or longer) | the blind folding |
| A press or hold highlight | `FIG_SPRING_WEAR_FAST_EFFECTS` | every control's held state, the switch |
| A fade or a colour change | `FIG_SPRING_WEAR_DEFAULT_EFFECTS` (`_SLOW_` for a long fade) | the slice chart's highlight |

In one line, the rule is this. Use a spatial spring for position and size and an effects spring for alpha and colour.
Use expressive when something arrives or is let go, and standard when it leaves or when overshoot would look wrong.

- Step springs in `.step`, read `s.value` in `.draw`. Never advance motion in `.draw`.
- Write no spring numbers. The lint warns on a literal spec.

## Text

- **One role per use:**

| Use | Role | Colour |
| --- | --- | --- |
| A big reading (a temperature, the time left) | `FIG_TYPE_NUMERAL_LARGE` (100 px); `_MEDIUM` (80) on a tile | `onSurface` |
| A circular control's numeral | `FIG_TYPE_NUMERAL_DISPLAY` (96), scaled | `onSurface` |
| A screen or list title | `FIG_TYPE_TITLE_MEDIUM` | `onSurface` / `onBackground` |
| A short status line under a reading ("Focus", "Partly cloudy") | `FIG_TYPE_TITLE_SMALL` | `onSurfaceVariant`, `tertiary` when it needs the user |
| A row's label, a button's label | `FIG_TYPE_LABEL_MEDIUM` | the container's content colour |
| A row's secondary line, a small column label | `FIG_TYPE_LABEL_SMALL`, `FIG_TYPE_BODY_SMALL` | `onSurfaceVariant` |
| A sentence of explanation | `FIG_TYPE_BODY_MEDIUM` | `onSurfaceVariant` |
| Text along the rim | `FIG_TYPE_ARC_*` (`_BOTTOM` at the bottom) | as the use |

- **Text that varies goes through `fig_text_layer`** with a width and `max_lines`. `fig_text` doesn't wrap or cut.
- **Text in a container uses `fig_text_fit`** with `FIG_PAD_*` padding to pick the largest role that fits, and
  `fig_text_mid` to centre it on its cap height.
- **Keep text inside the circle.** Lists do it for you. Elsewhere, centre it.
- **Write plain words**: what the thing is or what happened. "Not answering", "No devices yet".

## Counts and progress

- **On a complication**: 7 visible characters at most. Use `FIG_COMP_RANGED_VALUE` for a value between a min and a max.
- **A ring or a bar on a screen**: a track in `track` and the progress in `primary`, moved only in whole steps, so a still screen
  sends nothing between changes.
- **Say what the number is** beside it: "3 are on", "2:54 left", "Battery 72 %".
