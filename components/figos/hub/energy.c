// See energy.h. What is kept is the counter at each day's end, not what each day used: the difference between any two days
// is right whatever happened between them (the hub off, the plug out of the wall), and a day with nobody there to see its
// end is known not to be known. A key a device ("<id>") in a store of its own, 1.5 KB, written when a day ends and once an hour
// while the counter moves: a power cut loses no energy, for the plug has counted it, only which side of midnight it was on.
#include "energy.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "../sys/fig_clock.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "fig_store.h"
#include "history.h"
#include "hub.h"

#define WRITE_S 3600
#define LOW_S 660                        // a counter that went down is believed after this: two readings (some of Tuya's say 0 now and then)

static const fig_app_t KEPT = { .id = "energy" };

typedef struct {                         // on flash, as it is
    uint8_t v, reserved;
    uint16_t n;
    int32_t day;                         // the newest's
    uint32_t raw, off;                   // the counter as the plug says it, and what is added to it since it began again
    uint32_t c[NRG_DAYS];
} kept_t;
typedef struct {
    char id[24];
    bool has;                            // there is a record of it
    int32_t day;
    uint32_t raw, off, start, wrote;     // start: at the day's beginning; wrote: what flash has
    double at, low;                      // when it was written; when a lower one is to be believed (0: it isn't lower)
} meter_t;
static struct { meter_t *m; int n, cap; uint32_t seen, ver; int32_t day; double next; } E;

uint32_t nrg_version(void) { return E.ver; }
int nrg_used(void) { return fig_store_used(&KEPT); }
static uint32_t total(const meter_t *m) { return m->raw + m->off; }

/// Today as a number (days since 1 January 1970, by the clock here), and the seconds left of it.
static int32_t day_now(int *left)
{
    const time_t now = time(NULL);
    struct tm l;
    localtime_r(&now, &l);
    *left = 86400 - (l.tm_hour * 3600 + l.tm_min * 60 + l.tm_sec);
    const int m = l.tm_mon + 1, y = l.tm_year + 1900 - (m <= 2), era = y / 400, of = y - era * 400;
    return era * 146097 + of * 365 + of / 4 - of / 100 + (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + l.tm_mday - 1 - 719468;
}

// ----- on flash -----

/// Its record, or NULL (heap_caps_free).
static kept_t *load(const char *id)
{
    int n = 0;
    kept_t *const k = heap_caps_malloc(sizeof *k, MALLOC_CAP_SPIRAM);
    if (k && fig_store_get(&KEPT, id, k, sizeof *k, &n) == FIG_OK && n == (int)sizeof *k && k->v == 1 && k->n == NRG_DAYS) return k;
    heap_caps_free(k);
    return NULL;
}
/// The days moved so that the newest is `by` later: those between are not known. Sooner (the clock was put back): what was
/// later is gone.
static void turn(uint32_t *c, int32_t by)
{
    const int d = by > NRG_DAYS || by < -NRG_DAYS ? NRG_DAYS : by < 0 ? -by : by;
    if (!d) return;
    memmove(by > 0 ? c : c + d, by > 0 ? c + d : c, (size_t)(NRG_DAYS - d) * sizeof *c);
    memset(by > 0 ? c + NRG_DAYS - d : c, 0xFF, (size_t)d * sizeof *c);
}
/// The counter, as `day`'s. False: no memory for it now.
static bool write(meter_t *m, int32_t day, double t)
{
    kept_t *k = m->has ? load(m->id) : NULL;
    if (!k) {
        if (!(k = heap_caps_malloc(sizeof *k, MALLOC_CAP_SPIRAM))) return false;
        memset(k->c, 0xFF, sizeof k->c);
        k->day = day;
    }
    turn(k->c, day - k->day);
    k->v = 1; k->reserved = 0; k->n = NRG_DAYS;
    k->day = day; k->raw = m->raw; k->off = m->off;
    if (k->c[NRG_DAYS - 2] == NRG_NONE) k->c[NRG_DAYS - 2] = total(m);       // (nobody saw where the day began: it's counted from here)
    k->c[NRG_DAYS - 1] = total(m);
    const fig_err_t e = fig_store_put(&KEPT, m->id, k, sizeof *k);
    if (e) ESP_LOGW("energy", "%s isn't kept: %s", m->id, fig_err_str(e));
    m->has = true; m->day = day; m->start = k->c[NRG_DAYS - 2]; m->wrote = total(m); m->at = t;
    heap_caps_free(k);
    E.ver++;
    return true;
}

// ----- what is heard -----

static meter_t *find(const char *id) { for (int i = 0; i < E.n; i++) if (!strcmp(E.m[i].id, id)) return &E.m[i]; return NULL; }
static meter_t *meter_of(const char *id, double t)
{
    meter_t *m = find(id);
    if (m) return m;
    if (E.n == E.cap) {
        meter_t *const l = heap_caps_realloc(E.m, (size_t)(E.cap + 4) * sizeof *l, MALLOC_CAP_SPIRAM);
        if (!l) return NULL;
        E.m = l; E.cap += 4;
    }
    m = &E.m[E.n++];
    *m = (meter_t){ .at = t };
    snprintf(m->id, sizeof m->id, "%s", id);
    kept_t *const k = load(id);
    if (k) { m->has = true; m->day = k->day; m->raw = k->raw; m->off = k->off; m->start = k->c[NRG_DAYS - 2]; m->wrote = k->c[NRG_DAYS - 1]; }
    heap_caps_free(k);
    return m;
}
/// One device's counter as the list has it. When it wants to be looked at again.
static double count(const fig_thing_t *th, int32_t day, double t)
{
    meter_t *const m = meter_of(th->id, t);
    const uint32_t raw = (uint32_t)lroundf(fminf(fmaxf(th->energy, 0), 1e7f) * 100);
    if (!m) return t + 60;
    if (m->has && raw < m->raw) {
        if (m->low == 0) m->low = t + LOW_S;
        if (t < m->low) return m->low;
        m->off += m->raw;                                  // (it began again from nothing: here it goes on from where it was)
    }
    m->low = 0;
    if (m->has && day != m->day && total(m) != m->wrote && !write(m, m->day, t)) return t + 60;      // (a day over, as it ended)
    if (m->raw != raw) E.ver++;
    m->raw = raw;
    if ((!m->has || day != m->day || (total(m) != m->wrote && t >= m->at + WRITE_S)) && !write(m, day, t)) return t + 60;
    return total(m) == m->wrote ? 1e30 : m->at + WRITE_S;
}
double nrg_frame(void)
{
    const double t = fig_now();
    int left;
    if (!hist_days() || !fig__clock_known()) return 1e30;
    const int32_t day = day_now(&left);
    if (E.seen == fig_things_version() && day == E.day && t < E.next) return E.next;
    if (fig_nav_moving()) return t;                        // (a transition first: a write takes a few ms)
    E.seen = fig_things_version(); E.day = day; E.next = t + left;
    for (int i = 0; i < fig_things_count(); i++) {
        const fig_thing_t *th = fig_things_at(i);
        if (th->has & FIG_THING_ENERGY && th->reachable && isfinite(th->energy) && hist_kept(th->id)) E.next = fmin(E.next, count(th, day, t));
    }
    return E.next;
}

// ----- asked for -----

bool nrg_today(const char *id, float *kwh)
{
    const meter_t *m = find(id);
    if (!m || !m->has || m->day != E.day || !hist_days() || !hist_kept(id)) return false;
    *kwh = (float)(total(m) - m->start) / 100;
    return true;
}
uint32_t *nrg_days(const char *id, int *n, int32_t *last)
{
    const meter_t *m = find(id);
    kept_t *const k = load(id);
    int from = 0;
    if (!k) return NULL;
    if (m && m->has && m->day == k->day) k->c[NRG_DAYS - 1] = total(m);
    while (from < NRG_DAYS - 1 && k->c[from] == NRG_NONE) from++;
    *n = NRG_DAYS - from; *last = k->day;
    uint32_t *const out = (uint32_t *)(void *)k;           // (in the same block, at its start)
    memmove(out, k->c + from, (size_t)*n * sizeof *out);
    return out;
}
void nrg_forget(const char *id)
{
    meter_t *const m = find(id);
    if (m) { memmove(m, m + 1, (size_t)(E.m + E.n - m - 1) * sizeof *m); E.n--; }
    if (fig_store_get(&KEPT, id, NULL, 0, NULL) != FIG_ERR_NOT_FOUND) fig_store_delete(&KEPT, id);
    E.ver++;
}
void nrg_erase(void)
{
    fig_store_clear(&KEPT);
    E.n = 0; E.next = 0; E.ver++;
}
void nrg_words(float kwh, char *out, int n) { snprintf(out, n, kwh < 9.995f ? "%.2f" : kwh < 999.95f ? "%.1f" : "%.0f", kwh); }

void nrg_say(void)
{
    for (int i = 0; i < E.n; i++) {
        const meter_t *m = &E.m[i];
        float day = NAN;
        nrg_today(m->id, &day);
        printf("@HISTORY %s/e counter %.2f kWh, today %.2f, day %d%s%s\n", m->id, m->raw / 100.0f, day, (int)m->day, total(m) != m->wrote ? ", to be written" : "", m->low > 0 ? ", it went down" : "");
    }
}

#ifdef HOST
void nrg__restart(void) { heap_caps_free(E.m); memset(&E, 0, sizeof E); }
/// Days made up, for a scenario: more in winter's middle and at weekends, with two days nobody saw.
void nrg__make_up(int days)
{
    for (int i = 0; i < E.n; i++) {
        meter_t *const m = &E.m[i];
        kept_t *const k = load(m->id);
        if (!k) continue;
        uint32_t c = k->c[NRG_DAYS - 1];
        for (int d = NRG_DAYS - 2; d >= 0; d--) {
            const int back = NRG_DAYS - 2 - d;
            const uint32_t use = (uint32_t)(140 + 90 * sinf(d * 0.9f) + (d % 7 > 4 ? 120 : 0));
            if (d == NRG_DAYS - 2) c -= c < 87 ? c : 87; else c = c > use ? c - use : 0;
            k->c[d] = back > days || !c || back == 9 || back == 10 ? NRG_NONE : c;
        }
        fig_store_put(&KEPT, m->id, k, sizeof *k);
        m->start = k->c[NRG_DAYS - 2];
        heap_caps_free(k);
    }
    E.ver++;
}
#endif
