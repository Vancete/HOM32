# HOM32.link

The home's devices and what they measured, on a web page: <https://hom32.link> (the same as <https://hom32-bcb54.web.app>), which can be installed as an app. The hub sends,
the page shows. Nothing is commanded from it: a light is switched on the glass, not from the web.

| Where | What |
| --- | --- |
| `components/figos/hub/link.c`, `link_ui.c` | the hub's side: links, sends; its page in Settings |
| `hom32-link`, a project of its own, not published yet | the page, the rules that say who may read and write what (there is no server of ours: they are all there is), their tests and how they are published |

## Linking a hub

1. A person signs in to the page with Google. The first time, it makes their **panel**: an identifier of six characters, A to Z and 0 to 9, which
   stays theirs.
2. "Link a hub" shows it with a **password** of two characters, good for one hub and fifteen minutes. When it runs out, or somebody uses it,
   the page makes another.
3. On the hub, Settings › HOM32.link › Link: the eight characters, on a keyboard with only capitals and figures. Five seconds later the devices are on
   the page.

A panel has as many hubs as are linked to it: "Add another hub", on a hub's page, or "Link a hub" in the account's menu. Unlinking on the hub leaves on the page what it had sent, and says so; "Remove this hub" on the
page deletes it all, and the hub finds out the next time it sends and says "It was removed on the web". The owner can let other Google accounts see a hub: the hub
doesn't know with whom, and can't read it.

## How the hub signs in

The hub is a user of the Firebase project with no name (an anonymous one, made by its first request). In one commit it writes its uid in the panel's `used`
and makes its own document with the password in it; the rules let both through or neither, and compare the password there. From then on:

- it writes under `boards/<its uid>`, and nowhere else. It can't read what is in the panel, nor another hub's values: one taken apart gives away its
  own and no more;
- its refresh token is on its flash; the token it gets with it lasts an hour and is only in memory. Neither is printed, by the log or by the console;
- the page never sees them, and a person can't write a value, only delete it.

**Two characters are 1,296 passwords.** Whoever knew the identifier of a panel and tried them all in those fifteen minutes could put a hub of their
own in it, with values made up. They would read nothing, and the page shows it as one more hub, which its owner removes. The identifier is one in two thousand
million, and only its owner and those a hub is shared with see it: don't publish it.

## What is sent, and when

- **The devices**: their names, rooms, kinds and values, in one text (`things`). A door, a light or a leak goes three seconds after it changes; a measure
  within a minute; and something goes every ten minutes in any case. After 25 minutes with nothing, the page says so.
- **The history**, after each ten minutes: each value's last 24 hours whole (`days`, 288 bytes) and, once an hour, the days with a new
  hour (`months`, 96 bytes a day: the lowest and the highest of each hour, by UTC). It is what the hub keeps
  ([hub.md](hub.md#what-the-devices-measured)), as it keeps it: numbers of 16 bits, `INT16_MIN` where there is none, degrees and % by 100, watts by 5.
  With more than twelve devices it goes every half hour.
- What a power cut or a night without Wi-Fi left out goes with the next one, as far back as the hub keeps it: 24 hours, 7 or 30 days. On the web
  it stays, so its chart of a year fills up as time goes by.
- After a failure it waits 1, 5, 15 and then 30 minutes. Its page in Settings says when something last arrived, or why not.

**Who gets it.** Google, whose Firestore keeps it, in Madrid (`europe-southwest1`), the panel's owner, and the accounts the owner shares the hub with. Whoever administers the Firebase project can see it too. Not the Wi-Fi's password, the Zigbee network's
key, or the city of the weather. Until a hub is linked nothing is sent or asked.

## What is in Firestore

```
users/{person}                      id (their panel), since
panels/{id}                         owner, pass, until, used (the hub that used the password)
boards/{hub}                        panel, pass, name, title (the person's name for it), fw, since, seen, things, gone (unlinked)
boards/{hub}/days/{series}          panel, s, last (the newest slot: seconds / 600), v (144 numbers)
boards/{hub}/months/{series.YYYYMM} panel, s, m, d { d01 … d31 } (24 × lowest, highest)
```

A series is a thing's id and `t`, `h` or `w`: `zb:a4c1…ffff.t`. `link.c` writes them and the page's `series.js` reads them:
a change here is a change there.

## Its cost

Firebase's free plan (Spark) gives a day 20,000 writes and 50,000 reads, and 1 GB. A hub with five devices makes about 3,000 writes: some six such hubs. Over
that, Firestore refuses until the next day; the hub says "The web doesn't answer" and sends what is missing afterwards. Nothing is ever charged on that
plan. hom32.link is open to anyone with a HOM32, and they all share those numbers. A page open reads a document each time one changes, about a thousand a day; for whoever it is
shared with, the rules read one more each time they ask.

**A project of your own** would have its own numbers, and nobody else would administer it. In the firmware it takes `API_KEY` and `DOCS` in `hub/link.c` and `LINK_SITE`
in `hub/link.h`; the page and its rules aren't published yet.

On the board, measured on 27 December 2026 with five devices: a request takes 1.0 to 2.0 s; linking and sending seven days of nine values,
five requests. At rest it takes 2 KB, and while it asks, 62 KB were still free at the lowest.

## What to know

- **Don't turn on "delete anonymous users after 30 days"** in the project (Identity Platform offers it): the hubs are anonymous users.
- What a device sent stays in Firestore after it is removed from the hub, and the page no longer shows it. "Remove this hub" deletes it with the rest.
- `h16-link.scn` plays the hub's side, with Firebase's answers in `scenarios-480/link/`; the page's project tests the rules, and with
  `test/firmware.mjs` that it can read what the firmware sends.

## Why Firebase, and this way

The owner had the database there already. Firestore's REST interface needs nothing in the firmware but the HTTPS client it had for the weather: its own
library would be another 200 KB and a connection always open, 45 KB of the 150 there are. The free plan has no server code, so the password is
checked by the rules, and that is why it goes into the hub's own document, which only the hub, that panel's owner and those it is
shared with can read, once the password is used up.
