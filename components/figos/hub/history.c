// See history.h. While a value holds, its time counts: a slot's number is the mean over the ten minutes, not of the reports
// that happened to come. On flash each series (a thing's value) has two keys in a store of its own, "<id>/t" and "<id>/t+"
// (t temperature, h humidity, w watts): linear, the newest last, written whole, 296 bytes every ten minutes and up to 2.9 KB
// every hour, a series a frame so none is late. What wasn't written when the power went is ten minutes at most; the hours a
// restart cut are made again from the day's ring.
#include "history.h"
#include "energy.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "../sys/fig_clock.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "fig_console.h"
#include "fig_store.h"
#include "hub.h"

#define SERIES 30                        // two keys each: the C6's store has 64 for one app (core/store.h)
#define HOUR_SLOTS (3600 / HIST_SLOT_S)
#define DAY_S 86400

static const fig_app_t KEPT = { .id = "history" };         // (its own keys and quota, apart from the devices')

typedef struct { uint8_t v, what; uint16_t n; uint32_t last; } head_t;      // of both rings; last: the newest one's slot or hour
typedef struct { head_t h; int16_t v[HIST_DAY]; } day_t;
typedef struct {
    char id[24];
    uint16_t what;
    bool there, has;                     // in the list now; a value holds
    bool dueDay, dueHour;                // closed, to be written
    float v, acc, secs;                  // the value, and this slot's sum over its seconds
    float lo, hi;                        // this hour's; lo > hi: none
    double since;                        // the value's time counted up to here
    int16_t out, hlo, hhi;               // what is to be written, and for when
    uint32_t outSlot, outHour;
} series_t;
static struct {
    int days, n, cap;
    uint32_t slot;                       // the slot being filled; 0: the time isn't known
    uint32_t seen, ver, swept;           // the things' version last looked at; this file's; the day of the last sweep
    bool sweep, full, over;              // over: more values than SERIES
    char *off;                           // the things not kept: "\nID\nID\n"; NULL: none
    series_t *s;
} *H;

// ----- numbers -----

static const struct { uint16_t what; char key; float k; } WHAT[] = { { FIG_THING_TEMPERATURE, 't', 100 }, { FIG_THING_HUMIDITY, 'h', 100 }, { FIG_THING_POWER, 'w', 5 } };
#define NWHAT (int)(sizeof WHAT / sizeof WHAT[0])
static int which(int what) { for (int i = 0; i < NWHAT; i++) if (WHAT[i].what == what) return i; return 0; }
float hist_value(int what, int16_t v) { return v / WHAT[which(what)].k; }
static int16_t packed(int what, float v)
{
    const float x = roundf(v * WHAT[which(what)].k);
    return (int16_t)(x > 32767 ? 32767 : x < -32767 ? -32767 : x);
}
static float value_of(const fig_thing_t *t, int what) { return what == FIG_THING_TEMPERATURE ? t->temperature : what == FIG_THING_HUMIDITY ? t->humidity : t->power; }
static void key_of(const char *id, int what, bool hours, char out[32]) { snprintf(out, 32, "%s/%c%s", id, WHAT[which(what)].key, hours ? "+" : ""); }

// ----- the rings -----

/// A ring of n entries of w numbers whose newest is `last`, moved so that its newest is `now`: what's between is empty, and
/// with the clock put back what was later is gone.
static void turn(int16_t *v, int n, int w, uint32_t last, uint32_t now)
{
    const uint32_t far = now > last ? now - last : last - now;
    const int d = far > (uint32_t)n ? n : (int)far, keep = (n - d) * w;
    int16_t *const from = now > last ? v + d * w : v, *const to = now > last ? v : v + d * w, *const gap = now > last ? v + keep : v;
    if (!d) return;
    memmove(to, from, (size_t)keep * sizeof *v);
    for (int i = 0; i < d * w; i++) gap[i] = HIST_NONE;
}
static bool get_day(const char *id, int what, day_t *d)
{
    char k[32];
    int n = 0;
    key_of(id, what, false, k);
    return fig_store_get(&KEPT, k, d, sizeof *d, &n) == FIG_OK && n == (int)sizeof *d && d->h.v == 1 && d->h.n == HIST_DAY;
}
/// The hours kept, in memory of their own (heap_caps_free); NULL: none.
static head_t *get_hours(const char *id, int what)
{
    char k[32];
    int n = 0;
    key_of(id, what, true, k);
    fig_store_get(&KEPT, k, NULL, 0, &n);
    head_t *h = n > (int)sizeof *h ? heap_caps_malloc((size_t)n, MALLOC_CAP_SPIRAM) : NULL;
    if (h && fig_store_get(&KEPT, k, h, n, NULL) == FIG_OK && h->v == 1 && n == (int)sizeof *h + h->n * 4) return h;
    heap_caps_free(h);
    return NULL;
}
static void span(int16_t p[2], int16_t lo, int16_t hi)
{
    if (lo == HIST_NONE) return;
    if (p[0] == HIST_NONE || lo < p[0]) p[0] = lo;
    if (p[1] == HIST_NONE || hi > p[1]) p[1] = hi;
}
static void put(const char *k, const void *v, int n)
{
    const fig_err_t e = fig_store_put(&KEPT, k, v, n);
    if (e && !H->full) ESP_LOGW("history", "%s isn't kept: %s", k, fig_err_str(e));
    H->full = e == FIG_ERR_FULL || e == FIG_ERR_QUOTA;
    H->ver++;
}
static void write_day(const char *id, int what, uint32_t slot, int16_t v)
{
    char k[32];
    day_t d;
    if (!get_day(id, what, &d)) {
        d.h = (head_t){ 1, (uint8_t)which(what), HIST_DAY, slot };
        for (int i = 0; i < HIST_DAY; i++) d.v[i] = HIST_NONE;
    }
    turn(d.v, HIST_DAY, 1, d.h.last, slot);
    d.h.last = slot;
    d.v[HIST_DAY - 1] = v;
    key_of(id, what, false, k);
    put(k, &d, sizeof d);
}
/// An hour closed: its own lowest and highest, and those of the hours before it that never were (a restart), from the day's ring.
static void write_hour(const char *id, int what, uint32_t hour, int16_t lo, int16_t hi)
{
    const int n = H->days * 24;
    day_t d;
    char k[32];
    head_t *const was = get_hours(id, what);
    head_t *const h = heap_caps_malloc(sizeof *h + (size_t)n * 4, MALLOC_CAP_SPIRAM);
    if (!h) { heap_caps_free(was); return; }
    int16_t (*const v)[2] = (void *)(h + 1);
    for (int i = 0; i < n; i++) v[i][0] = v[i][1] = HIST_NONE;
    *h = (head_t){ 1, (uint8_t)which(what), (uint16_t)n, hour };
    uint32_t last = hour > (uint32_t)n ? hour - (uint32_t)n : 0;                 // the newest hour already there
    if (was) {
        const int c = was->n < n ? was->n : n;
        memcpy(v + n - c, (int16_t (*)[2])(void *)(was + 1) + was->n - c, (size_t)c * 4);
        turn(v[0], n, 2, was->last, hour);
        last = was->last;
        heap_caps_free(was);
    }
    bool any = lo != HIST_NONE;
    span(v[n - 1], lo, hi);
    if (get_day(id, what, &d)) for (int i = 0; i < HIST_DAY; i++) {
        const uint32_t at = (d.h.last - (uint32_t)(HIST_DAY - 1 - i)) / HOUR_SLOTS;
        if (d.v[i] == HIST_NONE || at > hour || hour - at >= (uint32_t)n || (at <= last && at != hour)) continue;
        span(v[n - 1 - (int)(hour - at)], d.v[i], d.v[i]);
        any = true;
    }
    key_of(id, what, true, k);
    if (any) put(k, h, (int)sizeof *h + n * 4);
    heap_caps_free(h);
}

// ----- what holds now -----

/// The value's time up to t, counted.
static void feed(series_t *s, double t)
{
    const float dt = (float)(t - s->since);
    if (s->has && dt > 0) { s->acc += s->v * dt; s->secs += dt; }
    s->since = t;
}
static series_t *series_of(const char *id, int what, bool make)
{
    for (int i = 0; i < H->n; i++) if (H->s[i].what == what && !strcmp(H->s[i].id, id)) return &H->s[i];
    if (!make || H->n == SERIES) return NULL;
    if (H->n == H->cap) {
        series_t *l = heap_caps_realloc(H->s, (size_t)(H->cap + 6) * sizeof *l, MALLOC_CAP_SPIRAM);
        if (!l) return NULL;
        H->s = l; H->cap += 6;
    }
    series_t *s = &H->s[H->n++];
    *s = (series_t){ .what = (uint16_t)what, .lo = 1, .hi = 0, .since = fig_now() };
    snprintf(s->id, sizeof s->id, "%s", id);
    return s;
}
static void drop(int i) { memmove(&H->s[i], &H->s[i + 1], (size_t)(--H->n - i) * sizeof *H->s); }
/// The list changed: each value as it is from now on.
static void look(double t)
{
    const bool over = H->over;
    H->seen = fig_things_version(); H->over = false;
    for (int i = 0; i < H->n; i++) H->s[i].there = false;
    for (int i = 0; i < fig_things_count(); i++) {
        const fig_thing_t *th = fig_things_at(i);
        if (!(th->has & HIST_WHATS) || !hist_kept(th->id)) continue;
        for (int w = 0; w < NWHAT; w++) {
            series_t *s = th->has & WHAT[w].what ? series_of(th->id, WHAT[w].what, true) : NULL;
            if (!s) { H->over |= (th->has & WHAT[w].what) != 0; continue; }
            const float v = value_of(th, WHAT[w].what);
            const bool ok = th->reachable && isfinite(v);
            s->there = true;
            if (ok == s->has && v == s->v) continue;
            feed(s, t);
            s->has = ok;
            if (!ok) continue;
            s->v = v;
            if (s->lo > s->hi) s->lo = s->hi = v;
            s->lo = fminf(s->lo, v); s->hi = fmaxf(s->hi, v);
        }
    }
    for (int i = 0; i < H->n; i++) if (!H->s[i].there) { feed(&H->s[i], t); H->s[i].has = false; }
    if (over != H->over) H->ver++;
}
/// The slot being filled is over; `slot` is the one now.
static void close_slot(uint32_t slot, double t)
{
    const bool hour = slot / HOUR_SLOTS != H->slot / HOUR_SLOTS;
    for (int i = H->n - 1; i >= 0; i--) {
        series_t *s = &H->s[i];
        feed(s, t);
        if (s->secs > 0) { s->out = packed(s->what, s->acc / s->secs); s->outSlot = H->slot; s->dueDay = true; }
        s->acc = s->secs = 0;
        if (hour) {
            const bool any = s->lo <= s->hi;
            s->hlo = any ? packed(s->what, s->lo) : HIST_NONE; s->hhi = any ? packed(s->what, s->hi) : HIST_NONE;
            s->outHour = H->slot / HOUR_SLOTS;
            s->dueHour = H->days > 1;
            if (s->has) s->lo = s->hi = s->v; else { s->lo = 1; s->hi = 0; }
        }
        if (!s->there && !s->dueDay && !s->dueHour) drop(i);
    }
}
/// One of those waiting, written. True: there are more.
static bool write_one(void)
{
    for (int hours = 0; hours < 2; hours++) for (int i = 0; i < H->n; i++) {
        series_t *s = &H->s[i];
        if (!(hours ? s->dueHour : s->dueDay)) continue;
        if (fig_nav_moving()) return true;                 // (a transition first: a write takes a few ms)
        if (hours) { s->dueHour = false; if (H->days > 1) write_hour(s->id, s->what, s->outHour, s->hlo, s->hhi); }
        else { s->dueDay = false; write_day(s->id, s->what, s->outSlot, s->out); }
        return true;
    }
    return false;
}

// ----- what isn't wanted any more -----

/// A key to delete: the hours when only a day is kept, and what's older than what is kept of a thing no longer here.
static void old_key(const char *key, int len, void *ctx)
{
    char *const out = ctx, id[32];
    const char *slash = strrchr(key, '/');
    head_t h;
    (void)len;
    if (out[0] || !slash || fig_store_get(&KEPT, key, &h, sizeof h, NULL) != FIG_ERR_TOO_BIG) return;      // (its head alone copied)
    const bool hours = slash[1] && slash[2] == '+';
    snprintf(id, sizeof id, "%.*s", (int)(slash - key), key);
    const uint32_t each = hours ? 3600 : HIST_SLOT_S, now = (uint32_t)(time(NULL) / each), keep = (uint32_t)(H->days * (DAY_S / (int)each));
    if ((hours && H->days == 1) || (!fig_thing(id) && now > h.last && now - h.last > keep)) snprintf(out, 32, "%s", key);
}
static bool sweep_one(void)
{
    char k[32] = "";
    fig_store_keys(&KEPT, NULL, old_key, k);
    if (!k[0] || fig_store_delete(&KEPT, k) != FIG_OK) return false;
    H->ver++;
    return true;
}

// ----- the frame -----

static volatile int want;                // the console's (another task): 1 say, else hours + 2 to make up
static void say(void);
#ifdef HOST
static void make_up(int hours);
#endif
double hist_frame(void)
{
    if (!H) return 1e30;
    if (want == 1) say();
#ifdef HOST
    if (want > 1) make_up(want - 2);
#endif
    want = 0;
    const double t = fig_now();
    if (!H->days) return 1e30;
    if (H->seen != fig_things_version()) look(t);
    if (!fig__clock_known()) { H->slot = 0; return 1e30; }
    const time_t now = time(NULL);
    const uint32_t slot = (uint32_t)(now / HIST_SLOT_S);
    if (slot != H->slot) {
        if (H->slot) close_slot(slot, t);
        else for (int i = 0; i < H->n; i++) { H->s[i].acc = H->s[i].secs = 0; H->s[i].since = t; }       // (from here: the time wasn't known)
        H->slot = slot;
        if (H->swept != slot / HIST_DAY) { H->swept = slot / HIST_DAY; H->sweep = true; }
    }
    if (write_one()) return t;
    if (H->sweep) { H->sweep = sweep_one(); if (H->sweep) return t; }
    return t + (double)(HIST_SLOT_S - now % HIST_SLOT_S);
}

// ----- the user's choices -----

int hist_days(void) { return H ? H->days : 0; }
bool hist_settled(void)
{
    if (!H || !H->days) return true;
    if (H->slot != (uint32_t)(time(NULL) / HIST_SLOT_S)) return false;
    for (int i = 0; i < H->n; i++) if (H->s[i].dueDay || H->s[i].dueHour) return false;
    return true;
}
uint32_t hist_version(void) { return H ? H->ver : 0; }
bool hist_full(void) { return H && (H->full || H->over); }
int hist_used(void) { return fig_store_used(&KEPT) + nrg_used(); }
void hist_days_set(int days)
{
    char b[8];
    if (!H || days == H->days) return;
    snprintf(b, sizeof b, "%d", days);
    fig_settings_set(&HUB_APP, "hist", b);
    if (!H->days) H->slot = 0;                             // (what holds counts from now)
    H->days = days; H->ver++;
    H->seen = fig_things_version() - 1; H->sweep = days > 0;
    if (!days) H->n = 0;
}
/// Where a thing is among those not kept; NULL: it's kept.
static char *off_at(const char *id)
{
    char k[28];
    snprintf(k, sizeof k, "\n%s\n", id);
    return H && H->off ? strstr(H->off, k) : NULL;
}
bool hist_kept(const char *id) { return !off_at(id); }
void hist_keep(const char *id, bool on)
{
    if (!H || on == hist_kept(id)) return;
    const size_t n = H->off ? strlen(H->off) : 0, len = strlen(id) + 1;
    if (on) {
        char *const p = off_at(id);
        memmove(p, p + len, strlen(p + len) + 1);
    } else {
        char *const o = heap_caps_realloc(H->off, n + len + 2, MALLOC_CAP_SPIRAM);
        if (!o) return;
        snprintf(o + n, len + 2, "%s%s\n", n ? "" : "\n", id);
        H->off = o;
        for (int i = H->n - 1; i >= 0; i--) if (!strcmp(H->s[i].id, id)) drop(i);
    }
    if (strlen(H->off) > 1) put("off", H->off, (int)strlen(H->off) + 1);
    else { heap_caps_free(H->off); H->off = NULL; fig_store_delete(&KEPT, "off"); }
    H->ver++; H->seen = fig_things_version() - 1;
}
void hist_erase(void)
{
    if (!H) return;
    fig_store_clear(&KEPT);
    nrg_erase();
    if (H->off) put("off", H->off, (int)strlen(H->off) + 1);
    H->n = 0; H->full = false; H->ver++; H->seen = fig_things_version() - 1;
}
void hist_forget(const char *id)
{
    char k[32];
    if (!H) return;
    for (int i = H->n - 1; i >= 0; i--) if (!strcmp(H->s[i].id, id)) drop(i);
    for (int w = 0; w < 2 * NWHAT; w++) { key_of(id, WHAT[w / 2].what, w & 1, k); if (fig_store_get(&KEPT, k, NULL, 0, NULL) != FIG_ERR_NOT_FOUND) fig_store_delete(&KEPT, k); }
    nrg_forget(id);
    hist_keep(id, true);
    H->ver++;
}

// ----- reading it -----

bool hist_any(const char *id, int what)
{
    char k[32];
    key_of(id, what, false, k);
    return H && fig_store_get(&KEPT, k, NULL, 0, NULL) == FIG_OK;
}
bool hist_day(const char *id, int what, int16_t v[HIST_DAY], uint32_t *last)
{
    day_t d;
    if (!get_day(id, what, &d)) return false;
    memcpy(v, d.v, sizeof d.v);
    *last = d.h.last;
    return true;
}
bool hist_hours(const char *id, int what, int16_t (*v)[2], int hours, uint32_t *last)
{
    head_t *const h = get_hours(id, what);
    if (!h) return false;
    const int c = h->n < hours ? h->n : hours;
    for (int i = 0; i < hours - c; i++) v[i][0] = v[i][1] = HIST_NONE;
    memcpy(v + hours - c, (int16_t (*)[2])(void *)(h + 1) + h->n - c, (size_t)c * 4);
    *last = h->last;
    heap_caps_free(h);
    return true;
}
bool hist_range(const fig_thing_t *t, int what, float *lo, float *hi)
{
    day_t d;
    const uint32_t now = (uint32_t)(time(NULL) / HIST_SLOT_S);
    int16_t p[2] = { HIST_NONE, HIST_NONE };
    if (!get_day(t->id, what, &d)) return false;
    for (int i = 0; i < HIST_DAY; i++) if (d.h.last - (uint32_t)(HIST_DAY - 1 - i) + HIST_DAY >= now) span(p, d.v[i], d.v[i]);
    if (p[0] == HIST_NONE) return false;
    if (t->reachable && t->has & what) { const int16_t v = packed(what, value_of(t, what)); span(p, v, v); }
    *lo = hist_value(what, p[0]); *hi = hist_value(what, p[1]);
    return true;
}

// ----- the start, and the console's `history` -----

static void say(void)
{
    for (int i = 0; i < H->n; i++) {
        const series_t *s = &H->s[i];
        day_t d;
        int n = 0;
        if (get_day(s->id, s->what, &d)) for (int k = 0; k < HIST_DAY; k++) n += d.v[k] != HIST_NONE;
        printf("@HISTORY %s/%c %.2f, %.0f s of this slot, %d of the day's %d%s\n", s->id, WHAT[which(s->what)].key, s->has ? s->v : NAN, s->secs + (s->has ? fig_now() - s->since : 0), n, HIST_DAY,
               s->dueDay || s->dueHour ? ", to be written" : "");
    }
    nrg_say();
    printf("@OK history %d days, %d values, %d bytes on flash%s\n", H->days, H->n, hist_used(), H->full ? ", FULL" : "");
    fflush(stdout);
}
static void cmd_history(const char *a, const char *b)
{
    (void)b;
    if (!a || !a[0]) { want = 1; return; }
#ifdef HOST
    int h;
    if (sscanf(a, "sim %d", &h) == 1 && h >= 0) { want = h + 2; return; }
#endif
    printf("@ERR history\n");
}
void hist_init(void)
{
    char b[8];
    if (H) return;
    if (!(H = heap_caps_calloc(1, sizeof *H, MALLOC_CAP_SPIRAM))) return;
    const int d = fig_settings_get(&HUB_APP, "hist", b, sizeof b) ? atoi(b) : 7;
    H->days = d == 0 || d == 1 || d == 30 ? d : 7;
    H->seen = fig_things_version() - 1; H->ver = 1;
    int n = 0;
    fig_store_get(&KEPT, "off", NULL, 0, &n);
    if (n > 2 && (H->off = heap_caps_malloc((size_t)n + 1, MALLOC_CAP_SPIRAM))) {
        if (fig_store_get(&KEPT, "off", H->off, n, NULL) != FIG_OK) { heap_caps_free(H->off); H->off = NULL; }
        else H->off[n] = 0;
    }
    fig_console_add("history", cmd_history);
}

#ifdef HOST
/// The simulator's power cut: what was only in memory is gone.
void hist__forget(void)
{
    if (!H) return;
    nrg__restart();
    heap_caps_free(H->off); heap_caps_free(H->s); heap_caps_free(H);
    H = NULL;
}
/// Days made up, for a scenario: through the same rings, a slot at a time, with two hours missing yesterday.
static void make_up(int hours)
{
    const uint32_t now = (uint32_t)(time(NULL) / HIST_SLOT_S);
    look(fig_now());
    for (int i = 0; i < H->n; i++) {
        const series_t s = H->s[i];
        const float amp = s.what == FIG_THING_POWER ? 0 : s.what == FIG_THING_HUMIDITY ? -9 : 2.4f;
        float lo = 1, hi = 0, end = 0;
        for (uint32_t back = 0; back < 2; back++) for (uint32_t k = back ? now - (uint32_t)(hours * HOUR_SLOTS) : now; back ? k < now : k == now; k++) {
            const float h = (float)(k % HIST_DAY) / HOUR_SLOTS, day = (float)k / HIST_DAY;                   // (first where it ends, so that it ends at the value now)
            float v = amp * (sinf((h - 9) * FIG_PI / 12) + 0.5f * sinf(day * 1.3f) + 0.06f * sinf((float)k * 0.9f));
            if (!back) { end = v; break; }
            v += s.v - end;
            if (s.what == FIG_THING_POWER) v = k % 23 < 4 ? s.v * 1.6f : h > 7 && h < 23 ? s.v * (0.5f + 0.1f * sinf((float)k)) : 2;
            const bool gap = now - k > 60 && now - k <= 72;
            if (!gap) { write_day(s.id, s.what, k, packed(s.what, v)); if (lo > hi) lo = hi = v; lo = fminf(lo, v); hi = fmaxf(hi, v); }
            if (k % HOUR_SLOTS == HOUR_SLOTS - 1) {
                if (H->days > 1) write_hour(s.id, s.what, k / HOUR_SLOTS, lo <= hi ? packed(s.what, lo) : HIST_NONE, lo <= hi ? packed(s.what, hi) : HIST_NONE);
                lo = 1; hi = 0;
            }
        }
    }
    nrg__make_up(hours / 24);
    printf("@OK history sim %d\n", hours);
}
#endif
