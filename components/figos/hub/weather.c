// See weather.h. One question for the weather and one for the cities, both to Open-Meteo, both with no key. What comes back is
// anyone's (rule 7): every number is looked at before it is kept, every text cut to its place.
#include "weather.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "cJSON.h"
#include "esp_heap_caps.h"
#include "figos.h"
#include "../sys/fig_clock.h"

#define EVERY_S 1800
#define FRESH_S (3 * 3600)
#define AGAIN_S 600                      // its page asks again when what is known is older than this
#define TIMEOUT_MS 15000
#define URL_MAX 384
static const int RETRY_S[] = { 60, 300, 900, 1800 };

static struct {
    fig_place_t p;
    wx_t now;
    double at;                           // fig_now() when it came
    long long when;
} *W;                                    // NULL: no city
static bool have, fresh;
static int job, fails;
static double next;
static const char *why;                  // (English, as TR takes it)
static uint32_t ver = 1;

uint32_t wx_version(void) { return ver; }
bool wx_city(fig_place_t *out) { if (W && out) *out = W->p; return W != NULL; }
const wx_t *wx_now(void) { return W && have ? &W->now : NULL; }
bool wx_fresh(void) { return W && have && fig_now() - W->at < FRESH_S; }
long long wx_when(void) { return W && have ? W->when : 0; }
const char *wx_why(void) { return why ? TR(why) : NULL; }

// ----- the codes (WMO 4677, those Open-Meteo gives) -----

int wx_icon(int code, bool light)
{
    if (code <= 1) return light ? FIG_ICON_SUNNY : FIG_ICON_CLEAR_NIGHT;
    if (code == 2) return light ? FIG_ICON_PARTLY_CLOUDY_DAY : FIG_ICON_PARTLY_CLOUDY_NIGHT;
    if (code == 45 || code == 48) return FIG_ICON_FOGGY;
    if ((code >= 71 && code <= 77) || code == 85 || code == 86) return FIG_ICON_SNOWY;
    if (code >= 95) return FIG_ICON_THUNDERSTORM;
    if ((code >= 51 && code <= 57) || code == 61 || code == 66 || code == 80) return FIG_ICON_RAINY_LIGHT;
    if (code >= 63 && code <= 82) return FIG_ICON_RAINY;
    return FIG_ICON_CLOUD;
}
const char *wx_words(int code, bool light)
{
    switch (code) {
    case 0: return light ? TR("Sunny") : TR("Clear");
    case 1: return TR("Mostly clear");
    case 2: return TR("Partly cloudy");
    case 3: return TR("Cloudy");
    case 45: case 48: return TR("Fog");
    case 51: case 53: case 55: return TR("Drizzle");
    case 56: case 57: case 66: case 67: return TR("Freezing rain");
    case 61: return TR("Light rain");
    case 63: return TR("Rain");
    case 65: return TR("Heavy rain");
    case 71: return TR("Light snow");
    case 73: case 77: return TR("Snow");
    case 75: return TR("Heavy snow");
    case 80: case 81: return TR("Showers");
    case 82: return TR("Heavy showers");
    case 85: case 86: return TR("Snow showers");
    case 95: return TR("Thunderstorm");
    case 96: case 99: return TR("Storm with hail");
    default: return "";
    }
}
void wx_line(char *out, int n)
{
    if (!W) snprintf(out, n, "%s", TR("Pick a city"));
    else if (wx_fresh()) snprintf(out, n, "%s, %d\xC2\xB0", W->p.name, (int)lroundf(W->now.temp));
    else snprintf(out, n, "%s", W->p.name);
}

int wx_today(void)
{
    const time_t t = time(NULL);
    return W && have && t >= FIG_CLOCK_MIN ? (int)((t + W->now.offset) / 86400) : -1;
}

// ----- what came, read -----

/// Days since 1 January 1970 (years counted from March, so that a leap day is a year's last).
static int32_t date_of(int y, int m, int d)
{
    if (m <= 2) { y--; m += 12; }
    return 365 * y + y / 4 - y / 100 + y / 400 + (153 * (m - 3) + 2) / 5 + d - 1 - 719468;
}

static bool number(const cJSON *v, float lo, float hi, float *out)
{
    if (!cJSON_IsNumber(v)) return false;
    const float f = (float)v->valuedouble;
    if (!(f >= lo && f <= hi)) return false;                // (not a number either)
    *out = f;
    return true;
}
static bool field(const cJSON *o, const char *key, float lo, float hi, float *out) { return number(cJSON_GetObjectItemCaseSensitive(o, key), lo, hi, out); }
static const cJSON *nth(const cJSON *daily, const char *key, int i)
{
    const cJSON *a = cJSON_GetObjectItemCaseSensitive(daily, key);
    return cJSON_IsArray(a) ? cJSON_GetArrayItem(a, i) : NULL;
}
static bool read_weather(const cJSON *j, wx_t *w)
{
    const cJSON *c = cJSON_GetObjectItemCaseSensitive(j, "current"), *d = cJSON_GetObjectItemCaseSensitive(j, "daily");
    float f;
    memset(w, 0, sizeof *w);
    if (!field(c, "temperature_2m", -99, 99, &w->temp) || !field(c, "weather_code", 0, 99, &f)) return false;
    w->code = (uint8_t)f;
    if (!field(c, "apparent_temperature", -99, 99, &w->feels)) w->feels = NAN;
    w->humidity = field(c, "relative_humidity_2m", 0, 100, &f) ? (int8_t)f : -1;
    w->light = !field(c, "is_day", 0, 1, &f) || f > 0.5f;
    w->offset = field(j, "utc_offset_seconds", -86400, 86400, &f) ? (int32_t)f : 0;
    for (int i = 0; i < WX_DAYS; i++) {
        wx_day_t *o = &w->d[w->n];
        const cJSON *t = nth(d, "time", i);
        int y, m, dd;
        if (!cJSON_IsString(t) || sscanf(t->valuestring, "%4d-%2d-%2d", &y, &m, &dd) != 3 || y < 2000 || y > 2199 || m < 1 || m > 12 || dd < 1 || dd > 31) break;
        if (!number(nth(d, "weather_code", i), 0, 99, &f) || !number(nth(d, "temperature_2m_max", i), -99, 99, &o->hi) ||
            !number(nth(d, "temperature_2m_min", i), -99, 99, &o->lo)) continue;
        o->code = (uint8_t)f;
        o->rain = number(nth(d, "precipitation_probability_max", i), 0, 100, &f) ? (int8_t)f : -1;
        o->date = date_of(y, m, dd);
        w->n++;
    }
    return true;
}

// ----- asked for -----

static void failed(fig_err_t e)
{
    const int most = (int)(sizeof RETRY_S / sizeof RETRY_S[0]) - 1;
    why = e == FIG_ERR_OFFLINE ? TRN("No Wi-Fi") : TRN("Open-Meteo doesn\xE2\x80\x99t answer");
    next = fig_now() + RETRY_S[fails < most ? fails : most];
    fails++; ver++;
}
static void got(const fig_http_result_t *r, void *ctx)
{
    (void)ctx;
    wx_t w;
    job = 0;
    if (!W) return;
    if (r->status != 200 || !r->json || !read_weather(r->json, &w)) { failed(r->status ? FIG_ERR_NETWORK : r->error); return; }
    W->now = w; W->at = fig_now();
    const time_t t = time(NULL);
    W->when = t >= FIG_CLOCK_MIN ? (long long)t : 0;        // (before that no one has set the clock)
    have = true; why = NULL; fails = 0;
    next = W->at + EVERY_S;
    ver++;
}
static void ask(void)
{
    char url[URL_MAX];
    // (two decimals: about a kilometre, as near as a city needs)
    snprintf(url, sizeof url, "https://api.open-meteo.com/v1/forecast?latitude=%.2f&longitude=%.2f&timezone=auto&forecast_days=%d"
             "&current=temperature_2m,apparent_temperature,relative_humidity_2m,weather_code,is_day"
             "&daily=weather_code,temperature_2m_max,temperature_2m_min,precipitation_probability_max", W->p.lat, W->p.lon, WX_DAYS);
    job = fig_http_get(url, TIMEOUT_MS, got, NULL);
    if (job < 0) { failed((fig_err_t)job); job = 0; }
}
static void drop(void)
{
    if (job) fig_http_cancel(job);
    job = 0; have = fresh = false; why = NULL; fails = 0; next = 0;
    ver++;
}
void wx_city_set(const fig_place_t *p)
{
    if (!W) W = heap_caps_calloc(1, sizeof *W, MALLOC_CAP_SPIRAM);
    if (!W) return;
    drop();
    W->p = *p;
    fig_place_set(p);
}
void wx_off(void)
{
    drop();
    heap_caps_free(W);
    W = NULL;
    fig_place_clear();
}
void wx_poke(void) { if (W && !job && (why || !have || fig_now() - W->at > AGAIN_S)) next = 0; }

static volatile int want;                // the console's, done by the frame: 1 to say it, 2 + h to make it h hours older (a test's)
static void cmd_weather(const char *a, const char *b)
{
    int h;
    const char *n = a && !strncmp(a, "age", 3) ? (a[3] ? a + 3 : b) : NULL;
    want = n && sscanf(n, "%d", &h) == 1 && h >= 0 && h < 1000 ? 2 + h : 1;
}
static void answer(int what)
{
    if (what >= 2 && W && have) { W->at -= (what - 2) * 3600.0; next -= (what - 2) * 3600.0; }
    if (!W) printf("@OK weather: no city\n");
    else printf("@OK weather in %s: %s, %d s old, next in %d s, %d failed\n", W->p.name, have ? wx_words(W->now.code, W->now.light) : "nothing yet",
                have ? (int)(fig_now() - W->at) : -1, (int)(next - fig_now()), fails);
}
void wx_init(void)
{
    fig_console_add("weather", cmd_weather);
    if (!fig_place_chosen()) return;
    W = heap_caps_calloc(1, sizeof *W, MALLOC_CAP_SPIRAM);
    if (!W) return;
    fig_place_get(&W->p);
    next = fig_now() + 10;                                   // (Wi-Fi, the time and the devices first)
}
void wx_frame(void)
{
    if (want) { const int w = want; want = 0; answer(w); }
    if (!W) return;
    if (fresh != wx_fresh()) { fresh = !fresh; ver++; }
    if (job || fig_locked() || fig_now() < next) return;    // (with the screen off no one looks: asked as it comes on)
    if (!fig_http_online()) { static const char *const OFF = TRN("No Wi-Fi"); if (why != OFF) { why = OFF; ver++; } return; }
    ask();
}

// ----- a city by its name -----

static wx_found_t *F;
static int looking;
const wx_found_t *wx_found(void) { return F; }

/// Text from the net as the fonts have it: Latin-1; what is a Latin letter with another accent loses it, anything else is
/// left out. Cut between characters.
static void plain(char *out, size_t n, const char *s)
{
    static const char BASE[] = "AaAaAaCcCcCcCcDdDdEeEeEeEeEeGgGgGgGgHhHhIiIiIiIiIiIiJjKkkLlLlLlLlLlNnNnNnnNnOoOoOoOoRrRrRrSsSsSsSsTtTtTtUuUuUuUuUuUuWwYyYZzZzZzs";      // U+0100…017F
    size_t k = 0;
    const uint8_t *p = (const uint8_t *)s;
    while (*p) {
        uint32_t c = *p++;
        int more = c < 0x80 ? 0 : (c & 0xE0) == 0xC0 ? 1 : (c & 0xF0) == 0xE0 ? 2 : (c & 0xF8) == 0xF0 ? 3 : -1;
        if (more < 0) continue;
        if (more) c &= 0x3F >> more;
        for (; more && (*p & 0xC0) == 0x80; more--) c = c << 6 | (*p++ & 0x3F);
        if (more || c < 0x20 || c == 0x7F) continue;
        if (c >= 0x100 && c < 0x180) c = (uint8_t)BASE[c - 0x100];
        else if (c >= 0x218 && c <= 0x21B) c = (uint8_t)"SsTt"[c - 0x218];
        else if (c == 0x2019) c = '\'';
        else if (c >= 0x100 || (c >= 0x80 && c < 0xA0)) continue;
        if (k + (c < 0x80 ? 1 : 2) >= n) break;
        if (c < 0x80) out[k++] = (char)c;
        else { out[k++] = (char)(0xC0 | c >> 6); out[k++] = (char)(0x80 | (c & 0x3F)); }
    }
    out[k] = 0;
}
static void text_of(const cJSON *o, const char *key, char *out, size_t n)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, key);
    out[0] = 0;
    if (cJSON_IsString(v)) plain(out, n, v->valuestring);
}
static void cities(const fig_http_result_t *r, void *ctx)
{
    (void)ctx;
    looking = 0; ver++;
    if (!F) return;
    if (r->status != 200 || !cJSON_IsObject(r->json)) {
        F->state = WX_FAILED; F->offline = r->error == FIG_ERR_OFFLINE;
        F->why = r->error == FIG_ERR_OFFLINE ? TRN("No Wi-Fi") : TRN("Open-Meteo doesn\xE2\x80\x99t answer");
        return;
    }
    F->state = WX_DONE;
    const cJSON *a = cJSON_GetObjectItemCaseSensitive(r->json, "results"), *o;     // (none found: no such field)
    if (!cJSON_IsArray(a)) return;
    cJSON_ArrayForEach(o, a) {
        if (F->n == WX_FOUND) break;
        fig_place_t *p = &F->at[F->n].p;
        char area[52], land[48];
        text_of(o, "name", p->name, sizeof p->name);
        if (!p->name[0] || !field(o, "latitude", -90, 90, &p->lat) || !field(o, "longitude", -180, 180, &p->lon)) continue;
        text_of(o, "admin1", area, sizeof area);
        text_of(o, "country", land, sizeof land);
        snprintf(F->at[F->n].where, sizeof F->at[0].where, "%s%s%s", area, area[0] && land[0] ? ", " : "", land);
        F->n++;
    }
}
bool wx_find(const char *name)
{
    char url[URL_MAX];
    if (!F) F = heap_caps_malloc(sizeof *F, MALLOC_CAP_SPIRAM);
    if (!F) return false;
    if (looking) fig_http_cancel(looking);
    memset(F, 0, sizeof *F);
    while (*name == ' ') name++;
    snprintf(F->name, sizeof F->name, "%s", name);
    for (size_t l = strlen(F->name); l && F->name[l - 1] == ' '; ) F->name[--l] = 0;
    int k = snprintf(url, sizeof url, "https://geocoding-api.open-meteo.com/v1/search?count=%d&format=json&language=%s&name=", WX_FOUND, fig_lang() == FIG_LANG_ES ? "es" : "en");
    for (const char *s = F->name; *s && k < (int)sizeof url - 4; s++) {
        const uint8_t c = (uint8_t)*s;
        if ((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')) url[k++] = (char)c;
        else k += snprintf(url + k, sizeof url - (size_t)k, "%%%02X", c);
    }
    url[k] = 0;
    looking = fig_http_get(url, TIMEOUT_MS, cities, NULL);
    ver++;
    if (looking < 0) { looking = 0; F->state = WX_FAILED; F->why = TRN("Open-Meteo doesn\xE2\x80\x99t answer"); }
    return true;
}
void wx_find_end(void)
{
    if (looking) fig_http_cancel(looking);
    looking = 0;
    heap_caps_free(F);
    F = NULL;
}
