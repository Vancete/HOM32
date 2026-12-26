# The weather

A city's weather now and for five days more, on a page of its own and, if wanted, taking turns with the time on the clock. It comes from
[Open-Meteo](https://open-meteo.com/): no account, no key, one HTTPS request. `hub/weather.c` asks and reads, `hub/weather_ui.c` draws.

## What it does

- **Off until a city is picked.** Before that nothing is asked. Settings › Weather and Settings › Clock shows both lead to its page, whose
  button is the search.
- **A city by its name.** It is typed on the keyboard, and Open-Meteo answers with up to eight of that name, in the hub's language,
  each with its region and its country. A tap picks one. When none is found, or there is no Wi-Fi, the page says which, and what was typed
  is still there to correct.
- **Its page**: now (the icon, the temperature, what it feels like, the humidity, today's highest and lowest), a row a day (the icon, the
  chance of rain from 5 % up, the highest and the lowest), whether the clock shows it, another city, and Remove, which stops the
  requests. Once there is a city, the devices' list has a row for it too.
- **On the clock**: whole degrees, the city's name and the weather's icon under them.
- **Every half hour, while the screen is on.** With it off no one looks: it is asked as the screen comes on, if half an hour has gone.
  After a failure it waits 1, 5, 15 and then 30 minutes. Opening its page asks at once when the last answer is over ten minutes old.
- **Three hours old is no longer the weather now**: the clock shows `--`, and the page says why. Until then a failure isn't mentioned: the
  page's last line says when it was heard.
- **Nothing is kept on flash** but the city. After a restart it is asked again ten seconds in.
- **The day is the city's**, by the offset from UTC it answers with: at midnight there, yesterday's row goes, without asking again.

## What is sent, and to whom

Open-Meteo gets the city's coordinates, to two decimals (about a kilometre), or the name looked for; and, as any server does, the
home's internet address. It doesn't get the hub's name, its devices or where the home is.

## The two requests

```
https://api.open-meteo.com/v1/forecast?latitude=52.52&longitude=13.41&timezone=auto&forecast_days=6
  &current=temperature_2m,apparent_temperature,relative_humidity_2m,weather_code,is_day
  &daily=weather_code,temperature_2m_max,temperature_2m_min,precipitation_probability_max        941 bytes
https://geocoding-api.open-meteo.com/v1/search?count=8&format=json&language=es&name=Berl%C3%ADn             about 3 KB
```

`weather_code` is the WMO's: about 28 codes, for which the firmware already had the icons. The names come in any alphabet; the fonts have
Latin-1, so other Latin letters lose their accent and the rest is left out (a name with nothing left isn't listed).

What comes back is checked like the radio's: a number out of its bounds is as if it weren't there, a day that can't be read ends the
list, and without the temperature and the code there is no answer. `h15-weather.scn` plays it, with answers that make no sense too.

## On the board

Measured on 26 December 2026: a request takes 1.5 to 2.3 s, most of it the encrypted connection's sums. While it lasts it takes about
45 KB, 60 to 90 KB were still free at the lowest, and five seconds later everything is given back (`put_away()` in `core/http.c`): the hub rests with
the same 156 KB as without the weather. Its task takes turns with the frame loop: above it, what turns on the screen stood still for 0.7 s; below it,
the same thing left it no time and the request ran out of its 15 s. The firmware grew by 180 KB, nearly all of it the HTTPS client, which
nothing had used before.

## What to know

- **The credit.** Its data is CC BY 4.0, so the page says "Weather data by Open-Meteo.com". The cities come from
  [GeoNames](https://www.geonames.org/), through it.
- **Not for commercial use**, and 10,000 requests a day at most. A hub makes 48, if its screen never goes off.
- **Spain.** It mixes the models of the ECMWF, DWD's ICON and the GFS. AEMET's own fine model isn't in it.
- The chance of rain and the icon come from different sums and may disagree now and then.

## Why Open-Meteo

Wanted: the weather now and the next days, free, with no server of our own, small enough for a chip with about 150 KB of RAM free.

| Service | Key | Free up to | What it answers | Against |
| --- | --- | --- | --- | --- |
| **Open-Meteo** | none | 10,000 requests a day, not for commercial use | now and up to 16 days; under 1 KB for now and 6 days (measured) | the credit has to show |
| MET Norway | none | fair use; the program must say who it is | hours, 41 KB (measured) | no chance of rain; too long for this RAM; its root certificate isn't among the common ones |
| AEMET OpenData | by e-mail | 40 requests a minute | Spain's own forecast by town | two requests for each answer, a key for each user |
| OpenWeatherMap | account | see its page | steps of 3 hours | the key; a large credit |
| WeatherAPI | account | see its page | 3 days | the key |
| Pirate Weather | account | 10,000 a month | several days | the key |

## Sources

[Terms](https://open-meteo.com/en/terms), [licence](https://open-meteo.com/en/licence), [fields](https://open-meteo.com/en/docs);
[MET Norway](https://api.met.no/doc/TermsOfService); [AEMET](https://opendata.aemet.es/centrodedescargas/docs/FAQs220424.pdf);
[OpenWeatherMap](https://openweathermap.org/price); [WeatherAPI](https://www.weatherapi.com/pricing.aspx);
[Pirate Weather](https://pirateweather.net/). Read, and the sizes measured, on 26 December 2026.
