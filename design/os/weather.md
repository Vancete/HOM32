# The weather forecast: which service

December 2026. Nothing built. Wanted: the weather now and the next days, free, with no server of our own, small enough for a chip
with about 150 KB of RAM free.

**Recommended: [Open-Meteo](https://open-meteo.com/).** No account and no key, one HTTPS request, and it answers only the
fields it is asked for.

| Service | Key | Free up to | What it answers | Against |
| --- | --- | --- | --- | --- |
| **Open-Meteo** | none | 10,000 requests a day, not for commercial use | now and up to 16 days; 805 bytes for now and 5 days (measured) | the credit has to show |
| MET Norway | none | fair use; the program must say who it is | hours, 41 KB (measured) | no chance of rain; too long for this RAM; its root certificate isn't among the common ones |
| AEMET OpenData | by e-mail | 40 requests a minute | Spain's own forecast by town | two requests for each answer, a key for each user |
| OpenWeatherMap | account | see its page | steps of 3 hours | the key; a large credit |
| WeatherAPI | account | see its page | 3 days | the key |
| Pirate Weather | account | 10,000 a month | several days | the key |

A hub that asks once an hour makes 24 requests a day.

## One request

```
https://api.open-meteo.com/v1/forecast?latitude=52.52&longitude=13.41&timezone=auto&forecast_days=5
  &current=temperature_2m,weather_code,is_day
  &daily=weather_code,temperature_2m_max,temperature_2m_min,precipitation_probability_max
```

`weather_code` is the WMO's: about 28 codes, which the icons the firmware already has cover (sunny, partly cloudy, cloud, fog, light
rain, rain, snow, thunderstorm, and their nights). A town is found by name, in Spanish too:
`https://geocoding-api.open-meteo.com/v1/search?name=…&language=es`.

## What to know before building it

- **The credit.** Its data is CC BY 4.0: the page has to say "Weather data by Open-Meteo.com".
- **Privacy.** The service sees the place asked for and the home's internet address. Coordinates of a town, not of the house, are
  enough. It would be off until a place is chosen.
- **Spain.** It mixes the models of the ECMWF, DWD's ICON and the GFS. AEMET's own fine model isn't in it.
- The chance of rain and the icon come from different sums and may disagree now and then.
- The parts are there: `fig_http.h` (HTTPS with the common root certificates), `fig_place.h` (the place), the icons, and the clock
  face's values that take turns.

## How it could look

The temperature outside and its icon as one more value of the clock (Settings › Clock shows), and a page with the next five days.
"It is warmer outside than in" would then need no thermometer outside.

## Sources

[Terms](https://open-meteo.com/en/terms), [licence](https://open-meteo.com/en/licence), [fields](https://open-meteo.com/en/docs);
[MET Norway](https://api.met.no/doc/TermsOfService); [AEMET](https://opendata.aemet.es/centrodedescargas/docs/FAQs220424.pdf);
[OpenWeatherMap](https://openweathermap.org/price); [WeatherAPI](https://www.weatherapi.com/pricing.aspx);
[Pirate Weather](https://pirateweather.net/). Read, and the sizes measured, on 26 December 2026.
