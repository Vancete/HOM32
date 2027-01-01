# HOM32.link

The home's devices and what they measured, on a web page: <https://hom32.link> (the same as <https://hom32-bcb54.web.app>), which can be installed as an app. The hub sends,
the page shows; and, only if the hub's owner turns it on on its screen, the page can switch the devices too ([Control from the web](#control-from-the-web)).

| Where | What |
| --- | --- |
| `components/figos/hub/link.c`, `link_ui.c` | the hub's side: links, sends, listens; its page in Settings |
| `components/figos/hub/orders.c` | what is asked from the web: read, checked, carried out |
| `components/figos/core/http.c` (`fig_events_open`), `core/sse.c` | the connection kept open, and its events read a byte at a time |
| `hom32-link`, a project of its own, not published yet | the page, the rules that say who may read and write what (there is no server of ours: they are all there is), their tests and how they are published |

## Linking a hub

1. A person signs in to the page with Google. The first time, it makes their **panel**: an identifier of six characters, A to Z and 0 to 9, which
   stays theirs.
2. On the hub, Settings › HOM32.link › Link: it shows a **code** of eight characters, six and two, good for one panel and fifteen minutes.
3. On the page, "Link a hub": the code is typed there, or pasted. The hub sees it within three seconds (ten, if it has been waiting for over three minutes), and a few more later the
   devices are on the page. The hub's page needn't be left open: a card says "Hub linked".

A panel has as many hubs as are linked to it: "Add another hub", on a hub's page, or "Link a hub" in the account's menu. Unlinking on the hub leaves on the page what it had sent, and says so; "Remove this hub" on the
page deletes it all, and the hub finds out the next time it sends and says "It was removed on the web". The owner can let other Google accounts see a hub: the hub
doesn't know with whom, and can't read it.

## How the hub signs in

The hub is a user of the Firebase project with no name (an anonymous one, made by its first request). It makes the code itself, all of it by chance each time, and leaves it
at `codes/{code}` with its uid. Whoever types it reads from there which hub it is and, in one commit, makes that hub's document in their own panel, empty, and deletes the code; the rules let both
through or neither, and check that the code is that hub's and under fifteen minutes old. The hub asks for its own document until it is there, and then knows its panel. From then on:

- it writes under `boards/<its uid>`, and nowhere else. It can't read what is in the panel, nor another hub's values: one taken apart gives away its
  own and no more;
- its refresh token is on its flash; the token it gets with it lasts an hour and is only in memory. Neither is printed, by the log or by the console;
- the page never sees them, and a person can't write a value, only delete it; what they ask of a device goes elsewhere, below.

**The code is the proof of being in front of the hub.** It is one of a million million (32 to the eighth; no I, O, 0 or 1, which look alike), it can only be asked for whole, never
listed, and only by who is signed in with Google. Whoever read it over somebody's shoulder and typed it first would have that hub in their panel: its page in Settings says which panel it is linked to, and
"Unlink" takes it out. One that runs out of time is deleted by the hub; if the hub is cut off first, the document stays there and is good for nothing.

Until 1 January 2027 it was the other way round: the page showed the panel's identifier and a password of two characters, typed on the hub. The hubs linked that way go on as they were; their
document has `pass` where the others have `code`.

## Control from the web

Off until the hub's owner turns it on **on the hub's own screen**: Settings › HOM32.link › Web control, after a question. From then on, whoever signs in with the
panel's Google account, or with one the hub is shared with, switches lights and plugs, sets a light's brightness and white, moves blinds and sets a thermostat, on the page.
The page can't turn it on: it says where it is done. Turning on anything but a light is asked about first, for it could be a heater with nobody beside it.

- **The key.** Turning it on makes a key of 128 bits, another each time. The hub leaves it in two places: `control/{hub}` of Firestore, which the
  panel's owner can read, and those the hub is shared with while it is, and whose being there is what "on" means for the page; and `control/{hub}/key` of a second database, the
  **Realtime Database**, where nobody can read it. That one takes an order only from somebody signed in with Google who writes the key with it.
- **An order** is `{ i: the device, w: on, lv, wm, ps or tg, v: how much, k: the key, at: the server's time }`, in one of sixteen places
  (`control/{hub}/asked/{0…f}`) that the page uses in turns: what is there never grows, and the hub deletes nothing.
- **The hub listens** on one HTTPS connection it keeps open (Server-Sent Events): an order arrives in less than a tenth of a second. It checks the key again, that the device is
  its own and takes that, that the number is within its limits, that the order is not over 30 seconds old by the network's clock and that it hasn't
  done it already, for they come again with each connection. For half a minute after one it sends its devices as soon as they change, a second or three later.
- **Shared with one fewer**: whoever no longer has the hub may have kept the key. So the page, right after taking them out, writes the key itself in `control/{hub}/asked/void`: from that
  moment the database takes no order with it, also with the hub off, and nobody can undo that. The hub makes another when it hears, and only those who are left can read it. If the page couldn't
  write it, it says so: turning Web control off and on again on the hub does the same.
- **The page** shows it as done at once, and as the hub says from its next list on. With no word in 15 seconds: "The hub didn't answer".
- **Turned off**, or unlinked: the connection is closed first, on the spot, and then the key is deleted from both, now or when there is Wi-Fi again. With it off the hub has no
  connection open, and what anyone wrote would reach nobody.
- The server ends the connection when its token does, each hour: the hub is back in a few seconds, and does what was asked meanwhile. After a failure it waits 2, 10, 30, 60 and then 300 seconds.

Measured on the board on 30 December 2026: the connection takes 27 KB while it is open, and gives them back when it closes; with another request at the same time, 75 KB were still free at the
lowest. Six orders in a row came within 0.07 s of the server having them. Not tried yet: an order of a real account's to a real device, nor two accounts sharing a hub.

What this trusts: the Google accounts, the owner's and those it is shared with (whoever is in one can switch the home), and whoever administers the Firebase project, who could read the key and write an order.

## What is sent, and when

- **The devices**: their names, rooms, kinds and values, in one text (`things`). A door, a light or a leak goes three seconds after it changes; a measure
  within a minute; and something goes every ten minutes in any case. After 25 minutes with nothing, the page says so.
- **The history**, after each ten minutes: each value's last 24 hours whole (`days`, 288 bytes) and, once an hour, the days with a new
  hour (`months`, 96 bytes a day: the lowest and the highest of each hour, by UTC). It is what the hub keeps
  ([hub.md](hub.md#what-the-devices-measured)), as it keeps it: numbers of 16 bits, `INT16_MIN` where there is none, degrees and % by 100, watts by 5.
  With more than twelve devices it goes every half hour.
- **A plug's energy**, if it counts it: its counter at the end of each day, for a year ([hub.md](hub.md#what-a-plug-has-used); `days`, `….e`: 32 bits each, hundredths of a kWh,
  `UINT32_MAX` for a day nobody saw the end of; 1,464 bytes at most), once an hour; and with the devices, the counter now and today's.
- What a power cut or a night without Wi-Fi left out goes with the next one, as far back as the hub keeps it: 24 hours, 7 or 30 days. On the web
  it stays, so its chart of a year fills up as time goes by.
- After a failure it waits 1, 5, 15 and then 30 minutes. Its page in Settings says when something last arrived, or why not.

**Who gets it.** Google, whose Firestore keeps it, in Madrid (`europe-southwest1`), the panel's owner, and the accounts the owner shares the hub with. Whoever administers the Firebase project can see it too. What is asked of the devices goes through the Realtime Database, in Belgium (`europe-west1`), which keeps the last sixteen orders. Not the Wi-Fi's password, the Zigbee network's
key, or the city of the weather. Until a hub is linked nothing is sent or asked.

## What is in Firestore

```
users/{person}                      id (their panel), since
panels/{id}                         owner
codes/{code}                        board (the hub that shows it), made; gone once it is typed
boards/{hub}                        panel, code (the one it came in with), name, title (the person's name for it), fw, since, seen, things, gone (unlinked)
boards/{hub}/days/{series}          panel, s, last (the newest slot: seconds / 600), v (144 numbers)
boards/{hub}/days/{thing}.e          panel, s, last (the newest day, from 1 January 1970, by the hub's clock), v (up to 366 counters)
boards/{hub}/months/{series.YYYYMM} panel, s, m, d { d01 … d31 } (24 × lowest, highest)
control/{hub}                       panel, key (only while Web control is on)
```

Of a device in `things`: `i` its id, `n` its name, `r` its room, `k` its kind, `ok` it answers, `c` what it takes (the bits of `FIG_THING_*`: 1 on, 2 brightness, 4 white, 8 opening,
16 target), and its values: `on`, `act`, `lv`, `wm`, `ps`, `tg`, `t`, `h`, `w`, `b`, and of a meter `e` (kWh in all) and `ed` (today's).

A series is a thing's id and `t`, `h`, `w` or `e`: `zb:a4c1…ffff.t`. `link.c` writes them and the page's `series.js` reads them:
a change here is a change there.

## Its cost

Firebase's free plan (Spark) gives a day 20,000 writes and 50,000 reads, and 1 GB. A hub with five devices makes about 3,000 writes: some six such hubs. Over
that, Firestore refuses until the next day; the hub says "The web doesn't answer" and sends what is missing afterwards. Nothing is ever charged on that
plan. hom32.link is open to anyone with a HOM32, and they all share those numbers. A page open reads a document each time one changes, about a thousand a day; for whoever it is
shared with, the rules read one more each time they ask.

**A project of your own** would have its own numbers, and nobody else would administer it. In the firmware it takes `API_KEY`, `DOCS` and `ORDERS` in `hub/link.c` and `LINK_SITE`
in `hub/link.h`; the page and its rules aren't published yet.

On the board, measured on 27 December 2026 with five devices: a request takes 1.0 to 2.0 s; linking and sending seven days of nine values,
five requests. At rest it takes 2 KB, and while it asks, 62 KB were still free at the lowest.

## What to know

- **Don't turn on "delete anonymous users after 30 days"** in the project (Identity Platform offers it): the hubs are anonymous users.
- What a device sent stays in Firestore after it is removed from the hub, and the page no longer shows it. "Remove this hub" deletes it with the rest.
- `h19-control.scn` plays the control: each kind of order, those that aren't done, the connection cut, its hour over. `make fuzz` gives `sse.c` and `orders.c` events made of chance.
- `h16-link.scn` plays the hub's side, with Firebase's answers in `scenarios-480/link/`; the page's project tests the rules, and with
  `test/firmware.mjs` that it can read what the firmware sends.

## Why Firebase, and this way

The owner had the database there already. Firestore's REST interface needs nothing in the firmware but the HTTPS client it had for the weather: its own
library would be another 200 KB. It can't say a thing the moment it happens without that library, though, and to ask every few seconds would use up the free plan's reads: hence the
second database for the orders, which speaks over a plain HTTPS answer that never ends, and only for who wants the control. The free plan has no server code, so the code is
checked by the rules, and that is why it goes into the hub's own document: they compare it with the one in `codes/`, which goes in the same commit.
