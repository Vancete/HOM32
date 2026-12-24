# Joining a Wi-Fi network

Two ways, one service under both (`core/net.c`, `core/net_saved.c`):

1. **On the screen.** Settings › Wi-Fi lists the networks in reach. A tap on one opens the keyboard for its password.
2. **From a computer, over USB.** `bin/figos-board wifi`, or the web flasher: Improv Wi-Fi (improv-wifi.com/serial).

There is no set-up from a phone: figOS's hotspot, its web page and its QR codes were taken out of this firmware. A hidden
network can only be joined from the computer: the screen has no row for one.

## The screens (`sys/wifi_ui.c`, `sys/keyboard.c`)

| Row | What |
| --- | --- |
| The network now | its name and "Connected", "Joining", or why not and when the next try is; or "Not connected, Pick a network". A tap opens its page |
| In reach | the twelve strongest, with a padlock on those with a password. A tap opens the keyboard; an open network joins at once |
| Look again | another search |
| Saved | the saved ones that aren't in reach |

While a network is being joined the list shows it as "Connecting". Refused, it says "Wrong password" in its place, and a tap
asks for the password again. A saved network's page has its state, Join now (Try now after a failure), Disconnect for the one
it is on, and Forget, asked first.

The keyboard is a screen: four rows of keys as wide as the glass, a key for capitals, digits and signs, and Connect as the
bottom button. What is typed shows as dots and how many there are, never as text. A password has 8 characters at least, and until then the
button is quiet and says "Use at least 8". What was typed is never kept in a text cache and is wiped from memory when the
keyboard goes or the screen locks. The same keyboard names the devices.

## The network service

- **Saved networks:** up to 4, newest first. Every `pass*` key is a secret (`get` prints "(set)", the log hides the value). A
  network joined again moves to the front; a fifth drops the oldest.
- **Backoff:** a lost connection is retried at once, then after 2, 5, 15, 30, 60, 120 and then every 300 s. After 3 failures
  in a row on one network the next saved one is tried. "Try now" skips the wait.
- **Trying a new network:** the current one is left, the new one joined (two attempts, 30 s at most). It is saved only once
  it has worked; else the saved one is joined again and the reason shown.

## Improv over serial (`core/improv.c`, in the console's read loop)

Bytes from USB go through the Improv reader first; whatever isn't a packet goes on to the console. The commands are Wi-Fi
settings, current state, device information and scanned networks. The join runs while the console keeps reading. The packet
buffer is wiped after each packet, and nothing logs the password.

## Tested

In the simulator (`tools/host/scenarios/p11-wifi.scn`): the list, the keyboard, a password too short and a wrong one, an open
network, Forget, Disconnect, a network not found and one lost. On the C6 board: the list of networks in reach and the
keyboard. **No network has been joined from it on the C6**, which needs somebody to type a password.

Console: `wifi` (state), `wifi open`, `wifi scan`, `wifi retry`, `wifi join N`, `wifi forget N`. The simulator plays the
network with `console wifi sim up | joining | wrong-password | not-found | lost | no-scan`.
