// See link.h. The hub is a user of the Firebase project, one of its own with no name (Identity Toolkit's sign-up). It leaves a code
// made of chance in codes/, shows it, and looks every few seconds whether somebody has typed it on the page: that makes the hub's document,
// with the panel it is in. From then on it writes under boards/<itself> and nowhere else: the project's rules see to that
// (firestore.rules, in the page's project: design/os/link.md), so a hub taken apart gives away its own values and no more.
//
// One question at a time, each a TLS session of its own (two seconds, 45 KB while it lasts). What goes:
//   the devices   when something changed: 3 s after a door, a light, a leak; a measure, once a minute; and every ten minutes
//   the history   after each ten minutes: every value's last 24 hours whole, and the days with a closed hour not sent yet. So
//                 what a cut or a restart left out goes with the next one, as far back as the hub keeps it
// The refresh token is on flash, the token it brings (an hour long) in memory. Neither is ever printed.
//
// And, only once the user has said so here (link_control_set), it hears what the web asks of the devices: a key made here goes to the
// panel's owner and to a second database, the Realtime Database, which takes orders from who has it; those come one by one on a
// connection kept open (fig_events_open), and orders.c carries them out. With it off there is no key, no connection and no ear.
#include "link.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "../core/fig_version.h"
#include "../sys/fig_clock.h"
#include "cJSON.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_random.h"
#include "fig_http.h"
#include "fig_store.h"
#include "energy.h"
#include "history.h"
#include "hub.h"
#include "orders.h"

static const char *TAG = "link";

// (which project, not a secret: the web page has them too. What each one may do is the rules' to say)
#define API_KEY "AIzaSyC3sammVN8kTzbz2T5LE5A0vEJt270S1mQ"
#define DOCS "projects/hom32-bcb54/databases/(default)/documents"
#define FIRESTORE "https://firestore.googleapis.com/v1/" DOCS
#define ORDERS "https://hom32-bcb54-default-rtdb.europe-west1.firebasedatabase.app/control/"

#define TIMEOUT_MS 20000
#define BEAT_S 600                       // something goes at least so often: the page says when it stops
#define EVENT_S 3                        // after a door or a light changed, for what comes with it …
#define EVENT_GAP_S 15                   // … and between two of those
#define VALUE_S 10
#define VALUE_GAP_S 60
#define SETTLE_S 5                       // after a slot's end, and then once the history says it is written
#define AGAIN_S 2                        // until it does
#define MANY 12                          // with more things than this the history goes every half hour
#define FULL 4000                        // a question with this much in it takes no more
#define TOKEN_MAX 1400
#define RENEW_MAX 600
static const int RETRY_S[] = { 60, 300, 900, 1800 };
#define ASKED_S 30                       // after an order the devices go sooner, for so long: whoever gave it is looking
#define ASKED_DUE_S 1
#define ASKED_GAP_S 3
#define HEARD_S 60                       // a connection that lasted so long was a good one: the next is tried at once
#define CODE_S 900                       // a code's time: the rules' too
#define CODE_TRIES 3                     // (one that is somebody else's: another)
#define PEEK_S 3                         // has it been typed? … so often at first,
#define PEEK_LONG_S 10                   // and so after
#define PEEK_SOON_S 180
#define CODE_LATE_S 60                   // with no answer to the last look, it is over so long after
static const int EAR_S[] = { 2, 10, 30, 60, 300 };

static const fig_app_t KEPT = { .id = "link" };          // (keys of its own: panel, uid, renew, hour, key)

enum { S_SIGNUP, S_TOKEN, S_CODE, S_LOOK, S_SEND, S_LEAVE, S_KEY };
// IDLE: no code came, or nobody typed it, and who asked is kept for the next one; LEAVING: the panel is being told
enum { IDLE, ASKING, WAITING, ON, LEAVING };
enum { EAR_SHUT, EAR_OPENING, EAR_OPEN };
static struct {
    int mode;
    char panel[LINK_ID + 1], code[LINK_CODE + 1], uid[41];
    double codeEnd;
    int codes;                           // how many were somebody else's
    char *renew, *token;
    double tokenEnd;
    int job, step;
    double next;                         // nothing is asked before this
    int fails;
    // the devices
    uint32_t seen;                       // fig_things_version() last looked at
    uint32_t events, values;             // what was last sent, and what is on its way
    uint32_t events2, values2;
    double due, last, going;             // when they are to go; when something last arrived; when what is on its way was made
    bool telling;                        // they are in the question on its way
    // the history
    bool round;
    int cursor, to, things;              // which value and which of its parts comes next; after the one on its way
    uint32_t slot;                       // the slot this round is for
    uint32_t sentSlot, sentHour;         // the newest of each that has gone (the hour is kept on flash)
    // control from the web
    char key[ORDER_KEY + 1];             // "": off
    bool keyed;                          // the second database has it
    uint8_t keyVer, keyTold, keyGoing;   // which of its changes the panel knows; the one on its way there
    int ear, earFails;
    double earNext, earSince;            // it isn't opened before; when it was
    double asked;                        // when the last order came: the devices go sooner for a while
} *L;
static const char *why;                  // (English, as TR takes it)
static long long sentAt;
static uint32_t ver = 1;

int link_state(void) { return !L ? LINK_NONE : L->mode == ON ? LINK_ON : L->mode == ASKING ? LINK_ASKING : L->mode == WAITING ? LINK_WAITING : LINK_NONE; }
const char *link_panel(void) { return link_state() == LINK_ON ? L->panel : ""; }
const char *link_code(void) { return link_state() == LINK_WAITING ? L->code : ""; }
const char *link_why(void) { return why ? TR(why) : NULL; }
long long link_sent(void) { return sentAt; }
uint32_t link_version(void) { return ver; }
int link_control(void) { return link_state() != LINK_ON || !L->key[0] ? LINK_CONTROL_OFF : L->ear == EAR_OPEN ? LINK_CONTROL_ON : LINK_CONTROL_WAITING; }
static void because(const char *w) { if (why != w) { why = w; ver++; } }
void link_line(char *out, int n)
{
    if (link_state() != LINK_ON) snprintf(out, (size_t)n, "%s", TR("See the home on the web"));
    else if (why) snprintf(out, (size_t)n, "%s", TR(why));
    else snprintf(out, (size_t)n, TR("Linked to %s"), L->panel);
}

// ----- a text that grows -----

typedef struct { char *p; int n, cap; bool bad; } buf_t;
static bool room(buf_t *b, int more)
{
    if (b->bad) return false;
    if (b->n + more < b->cap) return true;
    const int cap = b->n + more + 1024;
    char *const p = cap > FIG_HTTP_BODY_MAX ? NULL : heap_caps_realloc(b->p, (size_t)cap, MALLOC_CAP_SPIRAM);
    if (!p) { b->bad = true; return false; }
    b->p = p; b->cap = cap;
    return true;
}
__attribute__((format(printf, 2, 3))) static void add(buf_t *b, const char *fmt, ...)
{
    va_list a, c;
    va_start(a, fmt); va_copy(c, a);
    const int n = vsnprintf(NULL, 0, fmt, a);
    if (n >= 0 && room(b, n + 1)) { vsnprintf(b->p + b->n, (size_t)n + 1, fmt, c); b->n += n; }
    va_end(c); va_end(a);
}
/// A name inside a JSON text that is itself inside one. What isn't whole UTF-8 (a name cut short) is left out: the server
/// refuses all of it otherwise.
static void add_name(buf_t *b, const char *s)
{
    for (const uint8_t *p = (const uint8_t *)s; *p;) {
        const int more = *p < 0x80 ? 0 : *p >= 0xC2 && *p < 0xE0 ? 1 : (*p & 0xF0) == 0xE0 ? 2 : *p >= 0xF0 && *p < 0xF5 ? 3 : -1;
        int k = 1;
        while (k <= more && (p[k] & 0xC0) == 0x80) k++;
        if (more < 0 || k <= more || *p < 0x20 || *p == 0x7F) { p++; continue; }
        if (*p == '"' || *p == '\\') add(b, *p == '"' ? "\\\\\\\"" : "\\\\\\\\");
        else add(b, "%.*s", more + 1, (const char *)p);
        p += more + 1;
    }
}
static void add_64(buf_t *b, const void *data, int n)
{
    static const char C[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    const uint8_t *d = data;
    if (!room(b, (n + 2) / 3 * 4 + 1)) return;
    for (int i = 0; i < n; i += 3) {
        const uint32_t v = (uint32_t)d[i] << 16 | (i + 1 < n ? d[i + 1] : 0u) << 8 | (i + 2 < n ? d[i + 2] : 0u);
        b->p[b->n++] = C[v >> 18]; b->p[b->n++] = C[v >> 12 & 63];
        b->p[b->n++] = i + 1 < n ? C[v >> 6 & 63] : '='; b->p[b->n++] = i + 2 < n ? C[v & 63] : '=';
    }
    b->p[b->n] = 0;
}

// ----- the devices, as the page reads them (its series.js) -----

static const char *const KIND[] = { "plug", "light", "blinds", "thermostat", "climate", "door", "motion", "leak", "smoke", "other" };
static uint32_t mix(uint32_t h, uint32_t v) { for (int i = 0; i < 4; i++) { h = (h ^ (v & 0xFF)) * 16777619u; v >>= 8; } return h; }
static uint32_t mix_s(uint32_t h, const char *s) { while (*s) h = (h ^ (uint8_t)*s++) * 16777619u; return mix(h, 0); }
static float fit(float v, float lo, float hi) { return isfinite(v) ? fminf(fmaxf(v, lo), hi) : lo; }
static int whole(float v, float lo, float hi) { return (int)lroundf(fit(v, lo, hi)); }
/// Watts, as coarse as a change of them matters: they are never still.
static int coarse(float w)
{
    const float a = fabsf(fit(w, -99999, 99999)), step = a < 10 ? 2 : a < 100 ? 10 : a < 1000 ? 50 : 200;
    return (int)lroundf(a / step) + (int)step * 1000;
}
#define CAN (FIG_THING_ON | FIG_THING_LEVEL | FIG_THING_WARMTH | FIG_THING_POSITION | FIG_THING_TARGET)       // what can be asked of a thing: bits, as they are
/// What there is to tell: of what happens, and of what is measured.
static void sums(uint32_t *events, uint32_t *values)
{
    uint32_t e = 2166136261u, v = e;
    for (int i = 0; i < fig_things_count(); i++) {
        const fig_thing_t *t = fig_things_at(i);
        e = mix_s(mix_s(mix_s(e, t->id), t->name), t->room);
        e = mix(e, (uint32_t)t->has << 16 | (uint32_t)t->kind << 8 | (uint32_t)t->reachable << 2 | (uint32_t)(t->on && t->has & FIG_THING_ON) << 1 | (uint32_t)(t->active && t->has & FIG_THING_ACTIVE));
        e = mix(e, t->can & CAN);
        if (t->has & FIG_THING_LEVEL) e = mix(e, (uint32_t)whole(t->level * 100, 0, 100));
        if (t->has & FIG_THING_WARMTH) e = mix(e, (uint32_t)whole(t->warmth * 100, 0, 100));
        if (t->has & FIG_THING_POSITION) e = mix(e, (uint32_t)whole(t->position * 100, 0, 100));
        if (t->has & FIG_THING_TARGET) e = mix(e, (uint32_t)whole(t->target * 10, -500, 1000));
        if (t->has & FIG_THING_TEMPERATURE) v = mix(v, (uint32_t)whole(t->temperature * 10, -990, 2000));
        if (t->has & FIG_THING_HUMIDITY) v = mix(v, (uint32_t)whole(t->humidity, 0, 100));
        if (t->has & FIG_THING_POWER) v = mix(v, (uint32_t)coarse(t->power));
        if (t->has & FIG_THING_ENERGY) v = mix(v, (uint32_t)whole(t->energy * 10, 0, 1e8f));
        if (t->has & FIG_THING_BATTERY) v = mix(v, (uint32_t)whole(t->battery, 0, 100));
    }
    *events = e; *values = v;
}
static void add_things(buf_t *b)
{
    add(b, "[");
    for (int i = 0; i < fig_things_count(); i++) {
        const fig_thing_t *t = fig_things_at(i);
        float day;
        add(b, "%s{\\\"i\\\":\\\"", i ? "," : ""); add_name(b, t->id);
        add(b, "\\\",\\\"n\\\":\\\""); add_name(b, t->name);
        add(b, "\\\",\\\"r\\\":\\\""); add_name(b, t->room);
        add(b, "\\\",\\\"k\\\":\\\"%s\\\",\\\"ok\\\":%d", KIND[t->kind <= FIG_THING_OTHER ? t->kind : FIG_THING_OTHER], t->reachable);
        if (t->can & CAN) add(b, ",\\\"c\\\":%d", t->can & CAN);
        if (t->has & FIG_THING_ON) add(b, ",\\\"on\\\":%d", t->on);
        if (t->has & FIG_THING_ACTIVE) add(b, ",\\\"act\\\":%d", t->active);
        if (t->has & FIG_THING_LEVEL) add(b, ",\\\"lv\\\":%d", whole(t->level * 100, 0, 100));
        if (t->has & FIG_THING_WARMTH) add(b, ",\\\"wm\\\":%d", whole(t->warmth * 100, 0, 100));
        if (t->has & FIG_THING_POSITION) add(b, ",\\\"ps\\\":%d", whole(t->position * 100, 0, 100));
        if (t->has & FIG_THING_TARGET) add(b, ",\\\"tg\\\":%.1f", fit(t->target, -50, 100));
        if (t->has & FIG_THING_TEMPERATURE) add(b, ",\\\"t\\\":%.1f", fit(t->temperature, -99, 200));
        if (t->has & FIG_THING_HUMIDITY) add(b, ",\\\"h\\\":%d", whole(t->humidity, 0, 100));
        if (t->has & FIG_THING_POWER) add(b, ",\\\"w\\\":%d", whole(t->power, -99999, 99999));
        if (t->has & FIG_THING_ENERGY) add(b, ",\\\"e\\\":%.2f", fit(t->energy, 0, 1e7f));
        if (t->has & FIG_THING_ENERGY && nrg_today(t->id, &day)) add(b, ",\\\"ed\\\":%.2f", fit(day, 0, 1e5f));
        if (t->has & FIG_THING_BATTERY) add(b, ",\\\"b\\\":%d", whole(t->battery, 0, 100));
        add(b, "}");
    }
    add(b, "]");
}

// ----- the history -----

static const struct { int what; char key; } WHAT[] = { { FIG_THING_TEMPERATURE, 't' }, { FIG_THING_HUMIDITY, 'h' }, { FIG_THING_POWER, 'w' }, { FIG_THING_ENERGY, 'e' } };      // (energy: a document of its own sort, add_energy)
#define NWHAT (int)(sizeof WHAT / sizeof WHAT[0])
#define PARTS 4                          // of each value: the last 24 hours, and three months (30 days can touch three)
#define HOURS_MAX (30 * 24)

/// Days since 1 January 1970 as a date (UTC).
static void date_of(int32_t days, int *y, int *m, int *d)
{
    const time_t t = (time_t)days * 86400;
    struct tm tm;
    gmtime_r(&t, &tm);
    *y = tm.tm_year + 1900; *m = tm.tm_mon + 1; *d = tm.tm_mday;
}
/// Its hours' lowest and highest, v[*n - 1] the newest (heap_caps_free). Where only a day is kept they are the day's means'.
static int16_t (*hours_of(const char *id, int what, int *n, uint32_t *last))[2]
{
    const int days = hist_days();
    *n = days > 1 ? (days * 24 < HOURS_MAX ? days * 24 : HOURS_MAX) : 25;
    int16_t (*const v)[2] = heap_caps_malloc((size_t)*n * sizeof *v, MALLOC_CAP_SPIRAM);
    if (!v || (days > 1 && hist_hours(id, what, v, *n, last))) return v;
    int16_t day[HIST_DAY];
    uint32_t slot;
    *n = 25;
    if (!hist_day(id, what, day, &slot)) { heap_caps_free(v); return NULL; }
    for (int i = 0; i < *n; i++) v[i][0] = v[i][1] = HIST_NONE;
    *last = slot / 6;
    for (int i = 0; i < HIST_DAY; i++) {
        int16_t *const p = v[*n - 1 - (int)(*last - (slot - (uint32_t)(HIST_DAY - 1 - i)) / 6)];
        if (day[i] == HIST_NONE) continue;
        if (p[0] == HIST_NONE || day[i] < p[0]) p[0] = day[i];
        if (p[1] == HIST_NONE || day[i] > p[1]) p[1] = day[i];
    }
    return v;
}
static void add_doc(buf_t *b, const char *in, const char *id, char key, int month)
{
    char m[8] = "";
    if (month) snprintf(m, sizeof m, ".%d", month);
    add(b, "%s{\"update\":{\"name\":\"" DOCS "/boards/%s/%s/%s.%c%s\",\"fields\":{\"panel\":{\"stringValue\":\"%s\"},\"s\":{\"stringValue\":\"%s.%c\"},",
        b->p[b->n - 1] == '[' ? "" : ",", L->uid, in, id, key, m, L->panel, id, key);
}
static void add_day(buf_t *b, const char *id, int w)
{
    int16_t v[HIST_DAY];
    uint32_t last;
    if (!hist_day(id, WHAT[w].what, v, &last) || last <= L->sentSlot) return;
    add_doc(b, "days", id, WHAT[w].key, 0);
    add(b, "\"last\":{\"integerValue\":\"%u\"},\"v\":{\"bytesValue\":\"", (unsigned)last);
    add_64(b, v, sizeof v);
    add(b, "\"}}}}");
}
/// Its counter at the end of each day, for a year: all of it each time, once an hour like the months.
static void add_energy(buf_t *b, const char *id)
{
    int n;
    int32_t last;
    uint32_t *const v = L->slot / 6 - 1 > L->sentHour && hist_kept(id) ? nrg_days(id, &n, &last) : NULL;
    if (!v) return;
    add_doc(b, "days", id, 'e', 0);
    add(b, "\"last\":{\"integerValue\":\"%d\"},\"v\":{\"bytesValue\":\"", (int)last);
    add_64(b, v, n * (int)sizeof *v);
    add(b, "\"}}}}");
    heap_caps_free(v);
}
/// The days of one month that have an hour not sent yet, whole. back: how many months ago.
static void add_month(buf_t *b, const char *id, int w, int back)
{
    const uint32_t closed = L->slot / 6 - 1;               // the last hour that is over
    int n, y, m, d;
    uint32_t last;
    date_of((int32_t)(closed / 24), &y, &m, &d);
    for (int i = 0; i < back; i++) if (!--m) { m = 12; y--; }
    int16_t (*const v)[2] = hours_of(id, WHAT[w].what, &n, &last);
    if (!v) return;
    const uint32_t first = last - (uint32_t)(n - 1), end = last < closed ? last : closed;     // (the hours there are)
    uint32_t from = L->sentHour + 1 > first ? L->sentHour + 1 : first;
    uint32_t sent = 0;                                     // the days in it, a bit each
    for (int pass = 0; pass < 2 && from <= end; pass++) {
        for (uint32_t day = from / 24; day <= end / 24; day++) {
            int dy, dm, dd;
            date_of((int32_t)day, &dy, &dm, &dd);
            if (dy != y || dm != m) continue;
            if (pass) { if (sent >> dd & 1) add(b, ",\"d.d%02d\"", dd); continue; }
            int16_t h[24][2];
            bool any = false;
            for (uint32_t i = 0; i < 24; i++) {
                const uint32_t at = day * 24 + i;
                const bool in = at >= first && at <= end;
                h[i][0] = in ? v[at - first][0] : HIST_NONE; h[i][1] = in ? v[at - first][1] : HIST_NONE;
                any |= h[i][0] != HIST_NONE;
            }
            // (a day whose start is no longer kept, and is there already: only when more is gained than lost)
            const uint32_t start = day * 24, had = L->sentHour >= start && first > start ? (L->sentHour + 1 < first ? L->sentHour + 1 : first) - start : 0;
            const uint32_t gain = (end < start + 23 ? end : start + 23) + 1 - (from > start ? from : start);
            if (!any || (had && had >= gain)) continue;
            if (!sent) { add_doc(b, "months", id, WHAT[w].key, y * 100 + m); add(b, "\"m\":{\"integerValue\":\"%d\"},\"d\":{\"mapValue\":{\"fields\":{", y * 100 + m); }
            add(b, "%s\"d%02d\":{\"bytesValue\":\"", sent ? "," : "", dd);
            add_64(b, h, sizeof h);
            add(b, "\"}");
            sent |= 1u << dd;
        }
        if (!sent) break;
        add(b, pass ? "]}}" : "}}}}},\"updateMask\":{\"fieldPaths\":[\"panel\",\"s\",\"m\"");
    }
    heap_caps_free(v);
}
static void round_over(void)
{
    char k[12];
    const uint32_t hour = L->slot / 6 - 1;
    L->round = false;
    L->sentSlot = L->slot - 1;
    if (hour == L->sentHour) return;
    L->sentHour = hour;
    fig_store_put(&KEPT, "hour", k, snprintf(k, sizeof k, "%u", (unsigned)hour) + 1);
}

// ----- asked, and answered -----

static void got(const fig_http_result_t *r, void *ctx);
/// Who asks, for a header (heap_caps_free; NULL: no memory).
static char *bearer(void)
{
    const size_t n = strlen(L->token) + 8;
    char *const p = heap_caps_malloc(n, MALLOC_CAP_SPIRAM);
    if (p) snprintf(p, n, "Bearer %s", L->token);
    return p;
}
static bool ask(int step, const char *url, const char *type, const char *body, int len)
{
    char *auth = NULL;
    fig_http_header_t h = { "Authorization", NULL };
    if (step != S_SIGNUP && step != S_TOKEN && step != S_KEY) {
        if (!(auth = bearer())) return false;
        h.value = auth;
    }
    const int job = fig_http_request(&(fig_http_request_t){ .method = step == S_LOOK ? "GET" : step == S_KEY ? "PUT" : "POST", .url = url, .headers = auth ? &h : NULL, .nheaders = auth ? 1 : 0,
                                                             .body = body, .len = len, .content_type = type, .timeout_ms = TIMEOUT_MS }, got, NULL);
    heap_caps_free(auth);
    if (job <= 0) return false;
    L->job = job; L->step = step;
    return true;
}
static bool ask_signup(void)
{
    static const char B[] = "{\"returnSecureToken\":true}";
    return ask(S_SIGNUP, "https://identitytoolkit.googleapis.com/v1/accounts:signUp?key=" API_KEY, NULL, B, sizeof B - 1);
}
static bool ask_token(void)
{
    buf_t b = { 0 };
    add(&b, "grant_type=refresh_token&refresh_token=");
    for (const char *c = L->renew; *c; c++) add(&b, (*c >= '0' && *c <= '9') || (*c >= 'A' && *c <= 'Z') || (*c >= 'a' && *c <= 'z') || *c == '-' || *c == '_' ? "%c" : "%%%02X", *c);
    const bool ok = !b.bad && ask(S_TOKEN, "https://securetoken.googleapis.com/v1/token?key=" API_KEY, "application/x-www-form-urlencoded", b.p, b.n);
    heap_caps_free(b.p);
    return ok;
}
#define NOW(field) "{\"fieldPath\":\"" field "\",\"setToServerValue\":\"REQUEST_TIME\"}"
#define WHO "\"name\":{\"stringValue\":\"HOM32\"},\"fw\":{\"stringValue\":\"" FIG_OS_VERSION "\"}"
/// A code of this hub's, another each time, left where the page looks for it: nobody's who isn't told it.
static bool ask_code(void)
{
    static const char C[] = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";       // (no I, O, 0 or 1: the rules say the same. 32 of them, five bits each)
    buf_t b = { 0 };
    for (int i = 0; i < LINK_CODE; i++) L->code[i] = C[esp_random() % 32];
    add(&b, "{\"writes\":[{\"update\":{\"name\":\"" DOCS "/codes/%s\",\"fields\":{\"board\":{\"stringValue\":\"%s\"}}},\"updateTransforms\":[" NOW("made") "],"
            "\"currentDocument\":{\"exists\":false}}]}", L->code, L->uid);
    const bool ok = !b.bad && ask(S_CODE, FIRESTORE ":commit", NULL, b.p, b.n);
    heap_caps_free(b.p);
    return ok;
}
/// Its own document, and of it the panel alone (the answer has a limit).
static bool ask_look(void)
{
    char url[200];
    snprintf(url, sizeof url, FIRESTORE "/boards/%s?mask.fieldPaths=panel", L->uid);
    return ask(S_LOOK, url, NULL, NULL, 0);
}
static bool ask_leave(void)
{
    buf_t b = { 0 };
    add(&b, "{\"writes\":[{\"update\":{\"name\":\"" DOCS "/boards/%s\",\"fields\":{\"gone\":{\"booleanValue\":true}}},\"updateMask\":{\"fieldPaths\":[\"gone\"]},"
            "\"updateTransforms\":[" NOW("seen") "],\"currentDocument\":{\"exists\":true}},{\"delete\":\"" DOCS "/control/%s\"}]}", L->uid, L->uid);
    const bool ok = !b.bad && ask(S_LEAVE, FIRESTORE ":commit", NULL, b.p, b.n);
    heap_caps_free(b.p);
    return ok;
}
/// The second database's address of something of this hub's, with who asks (heap_caps_free; NULL: no memory).
static char *orders_url(const char *what)
{
    const size_t n = sizeof ORDERS + strlen(L->uid) + strlen(what) + strlen(L->token) + 16;
    char *const u = heap_caps_malloc(n, MALLOC_CAP_SPIRAM);
    if (u) snprintf(u, n, ORDERS "%s%s.json?auth=%s", L->uid, what, L->token);
    return u;
}
static bool ask_key(void)
{
    char *const u = orders_url("/key"), k[ORDER_KEY + 3];
    const bool ok = u && ask(S_KEY, u, NULL, k, snprintf(k, sizeof k, "\"%s\"", L->key));
    heap_caps_free(u);
    return ok;
}
static void ignored(const fig_http_result_t *r, void *ctx) { (void)r; (void)ctx; }
/// A code nobody typed: gone from there, if it can be told now. (Its time is over in any case.)
static void uncode(void)
{
    char url[sizeof FIRESTORE + 8 + LINK_CODE], *const auth = L->token && fig_now() < L->tokenEnd ? bearer() : NULL;
    const fig_http_header_t h = { "Authorization", auth };
    snprintf(url, sizeof url, FIRESTORE "/codes/%s", L->code);
    if (auth) fig_http_request(&(fig_http_request_t){ .method = "DELETE", .url = url, .headers = &h, .nheaders = 1, .timeout_ms = TIMEOUT_MS }, ignored, NULL);
    heap_caps_free(auth);
    L->code[0] = 0;
}
/// No key there either, nor what was asked. Said once: without the ear and with no key of the panel's it opens nothing.
static void unkey(void)
{
    if (L->job && L->step == S_KEY) { fig_http_cancel(L->job); L->job = 0; L->keyed = true; }      // (it may get there yet: this goes after it)
    char *const u = L->keyed && L->token && fig_now() < L->tokenEnd ? orders_url("") : NULL;
    if (u) fig_http_request(&(fig_http_request_t){ .method = "DELETE", .url = u, .timeout_ms = TIMEOUT_MS }, ignored, NULL);
    heap_caps_free(u);
    L->keyed = false;
}
static void ear_shut(void)
{
    if (L->ear == EAR_SHUT) return;
    fig_events_close();
    L->ear = EAR_SHUT;
    ver++;
}
/// Shut, and when it is tried again.
static void ear_later(void)
{
    const int most = (int)(sizeof EAR_S / sizeof EAR_S[0]) - 1;
    if (L->ear == EAR_OPEN && fig_now() - L->earSince >= HEARD_S) L->earFails = 0;
    ear_shut();
    L->earNext = fig_now() + EAR_S[L->earFails < most ? L->earFails : most];
    L->earFails++;
}
/// A key, another each time: what was asked with the last one is over. It goes to both databases, that of the orders first.
static void rekey(void)
{
    for (int i = 0; i < ORDER_KEY; i += 8) snprintf(L->key + i, 9, "%08x", (unsigned)esp_random());
    ear_shut();
    L->keyed = false; L->earNext = 0; L->earFails = 0;
    orders_forget();
    fig_store_put(&KEPT, "key", L->key, ORDER_KEY + 1);
    L->keyVer++;
    L->due = fig_now();
}
static void heard(const fig_events_t *e, void *ctx)
{
    (void)ctx;
    if (!L || !L->key[0]) return;
    const double t = fig_now();
    switch (e->what) {
    case FIG_EVENTS_OPEN: L->ear = EAR_OPEN; L->earSince = t; ver++; break;
    case FIG_EVENTS_SAID: {
        if (!strcmp(e->event, "auth_revoked") || !strcmp(e->event, "cancel")) {       // (the token's hour is over: another, and another connection)
            heap_caps_free(L->token); L->token = NULL;
            ear_later();
            break;
        }
        const int did = orders_heard(e->event, e->data, L->key, fig__clock_known() ? (long long)time(NULL) : 0);
        if (did == ORDERS_VOID) { ESP_LOGI(TAG, "another key: it is shared with fewer"); rekey(); }
        else if (did) {
            L->asked = t;
            L->due = fmin(L->due, t + ASKED_DUE_S);              // (what came of it, also when that is nothing)
        }
        break;
    }
    case FIG_EVENTS_OVER:
        if (e->status) ESP_LOGW(TAG, "not heard: HTTP %d", e->status);
        if (e->status == 401) { heap_caps_free(L->token); L->token = NULL; }
        ear_later();
        break;
    }
}
/// The key where the orders are taken first, and then the ear. False: it couldn't now.
static bool ear_open(void)
{
    if (!L->keyed) return ask_key();
    char *const u = orders_url("/asked");
    const fig_err_t e = u ? fig_events_open(u, heard, NULL) : FIG_ERR_NO_MEM;
    heap_caps_free(u);
    if (!e) { L->ear = EAR_OPENING; ver++; }
    else L->earNext = fig_now() + (e == FIG_ERR_BUSY ? 1 : 30);  // (the last one is still closing)
    return true;
}
/// What is due, as much of it as one question takes. *none: there was nothing after all.
static bool ask_send(bool tell, bool *none)
{
    buf_t b = { 0 };
    add(&b, "{\"writes\":[");
    L->telling = tell;
    L->going = fig_now();
    if (tell) {
        L->seen = fig_things_version();
        sums(&L->events2, &L->values2);
        add(&b, "{\"update\":{\"name\":\"" DOCS "/boards/%s\",\"fields\":{" WHO ",\"things\":{\"stringValue\":\"", L->uid);
        add_things(&b);
        add(&b, "\"}}},\"updateMask\":{\"fieldPaths\":[\"name\",\"fw\",\"things\"]},\"updateTransforms\":[" NOW("seen") "],\"currentDocument\":{\"exists\":true}}");
        L->keyGoing = L->keyVer;
        if (L->keyTold == L->keyVer) ;                           // (its owner has the key, or knows there is none)
        else if (L->key[0]) add(&b, ",{\"update\":{\"name\":\"" DOCS "/control/%s\",\"fields\":{\"panel\":{\"stringValue\":\"%s\"},\"key\":{\"stringValue\":\"%s\"}}}}", L->uid, L->panel, L->key);
        else add(&b, ",{\"delete\":\"" DOCS "/control/%s\"}", L->uid);
    }
    if (L->round) {
        if (L->things != fig_things_count()) { L->things = fig_things_count(); L->cursor = 0; }       // (another list: from its start)
        const int end = L->things * NWHAT * PARTS;
        for (L->to = L->cursor; L->to < end && b.n < FULL && !b.bad; L->to++) {
            const int part = L->to % PARTS, w = L->to / PARTS % NWHAT;
            const char *const id = fig_things_at(L->to / (PARTS * NWHAT))->id;
            if (WHAT[w].what == FIG_THING_ENERGY) { add_energy(&b, id); L->to += PARTS - 1 - part; continue; }
            if (!hist_any(id, WHAT[w].what)) { L->to += PARTS - 1 - part; continue; }
            if (!part) add_day(&b, id, w); else add_month(&b, id, w, PARTS - 1 - part);
        }
    }
    *none = !b.bad && b.p[b.n - 1] == '[';
    add(&b, "]}");
    const bool ok = !b.bad && !*none && ask(S_SEND, FIRESTORE ":commit", NULL, b.p, b.n);
    heap_caps_free(b.p);
    return ok;
}

static void quit(void)
{
    if (!L) return;
    if (L->job) fig_http_cancel(L->job);
    ear_shut();
    heap_caps_free(L->renew); heap_caps_free(L->token); heap_caps_free(L);
    L = NULL;
    ver++;
}
/// The hub isn't in the panel any more, for a reason of the panel's.
static void lost(void)
{
    ESP_LOGW(TAG, "out of its panel");
    unkey();
    fig_store_clear(&KEPT);
    quit();
    sentAt = 0;
    because(TRN("It was removed on the web"));
}
static void failed(fig_err_t e)
{
    const int most = (int)(sizeof RETRY_S / sizeof RETRY_S[0]) - 1;
    if (L->mode == WAITING) { L->next = fig_now() + PEEK_LONG_S; return; }       // (there is time yet)
    because(e == FIG_ERR_OFFLINE ? TRN("No Wi-Fi") : TRN("The web doesn\xE2\x80\x99t answer"));
    if (L->mode == LEAVING) { quit(); why = NULL; return; }        // (goodbye, said to no one: the page notices the silence)
    if (L->mode == ASKING) { L->mode = IDLE; ver++; return; }
    L->next = fig_now() + RETRY_S[L->fails < most ? L->fails : most];
    L->earNext = fmax(L->earNext, fig_now() + RETRY_S[0]);  // (it was its token, perhaps)
    L->fails++; ver++;
}
static bool take(char **to, const cJSON *j, const char *key, size_t max)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(j, key);
    if (!cJSON_IsString(v)) return false;
    const size_t n = strlen(v->valuestring);
    for (size_t i = 0; i < n; i++) if (v->valuestring[i] <= ' ' || v->valuestring[i] > '~' || v->valuestring[i] == '"') return false;       // (it goes into a header)
    char *const p = n && n < max ? heap_caps_malloc(n + 1, MALLOC_CAP_SPIRAM) : NULL;
    if (!p) return false;
    memcpy(p, v->valuestring, n + 1);
    heap_caps_free(*to);
    *to = p;
    return true;
}
static bool take_token(const cJSON *j, const char *token, const char *renew, const char *secs)
{
    const cJSON *s = cJSON_GetObjectItemCaseSensitive(j, secs);
    const int n = cJSON_IsString(s) ? atoi(s->valuestring) : 0;
    if (!take(&L->token, j, token, TOKEN_MAX) || !take(&L->renew, j, renew, RENEW_MAX)) return false;
    L->tokenEnd = fig_now() + (n > 300 && n <= 86400 ? n : 3600) - 120;
    return true;
}
/// Nobody typed it.
static void code_over(void)
{
    uncode();
    L->mode = IDLE; ver++;
    because(TRN("The code ran out of time"));
    if (!fig_nav_has(&FIG_SCREEN_LINK)) quit();             // (its page isn't there to do it)
}
static void save(void)
{
    char k[12];
    fig_store_txn_t *t = fig_store_begin(&KEPT);
    if (!t) return;
    fig_store_txn_put(t, "panel", L->panel, sizeof L->panel);
    fig_store_txn_put(t, "uid", L->uid, (int)strlen(L->uid) + 1);
    fig_store_txn_put(t, "renew", L->renew, (int)strlen(L->renew) + 1);
    fig_store_txn_put(t, "hour", k, snprintf(k, sizeof k, "%u", (unsigned)L->sentHour) + 1);
    const fig_err_t e = fig_store_commit(t);
    if (e) ESP_LOGW(TAG, "not kept: %s", fig_err_str(e));
}
static void joined(void)
{
    L->mode = ON; L->code[0] = 0;
    L->fails = 0; L->next = 0; L->sentHour = L->sentSlot = 0; L->slot = 0; L->due = 0;
    save();
    because(NULL);
    ver++;
    if (!fig_nav_showing(&FIG_SCREEN_LINK)) fig_notify(&HUB_APP, LINK_NAME, TR("Hub linked"), NULL, NULL);       // (its page says it otherwise)
}
/// A panel's name, as the page makes them.
static bool panel_ok(const char *s) { return strlen(s) == LINK_ID && strspn(s, "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789") == LINK_ID; }
static bool id_ok(const cJSON *v)
{
    if (!cJSON_IsString(v) || !v->valuestring[0] || strlen(v->valuestring) >= sizeof L->uid) return false;
    for (const char *c = v->valuestring; *c; c++) if (!((*c >= '0' && *c <= '9') || (*c >= 'A' && *c <= 'Z') || (*c >= 'a' && *c <= 'z'))) return false;
    return true;
}
/// Whether an answer of the token's service says that who asks is no longer anyone.
static bool nobody(const cJSON *j)
{
    static const char *const GONE[] = { "TOKEN_EXPIRED", "USER_DISABLED", "USER_NOT_FOUND", "INVALID_REFRESH_TOKEN" };
    const cJSON *m = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(j, "error"), "message");
    for (int i = 0; cJSON_IsString(m) && i < 4; i++) if (!strncmp(m->valuestring, GONE[i], strlen(GONE[i]))) return true;
    return false;
}

static void got(const fig_http_result_t *r, void *ctx)
{
    (void)ctx;
    if (!L || L->job != r->id) return;
    const int s = r->status, step = L->step;
    const cJSON *const j = cJSON_IsObject(r->json) ? r->json : NULL;
    L->job = 0;
    if (s == 401) { heap_caps_free(L->token); L->token = NULL; }
    if (s && s != 200) ESP_LOGW(TAG, "step %d: HTTP %d", step, s);
    switch (step) {
    case S_SIGNUP: {
        const cJSON *id = cJSON_GetObjectItemCaseSensitive(j, "localId");
        if (s != 200 || !id_ok(id) || !take_token(j, "idToken", "refreshToken", "expiresIn")) break;
        snprintf(L->uid, sizeof L->uid, "%s", id->valuestring);
        return;
    }
    case S_TOKEN: {
        if (s == 400 && nobody(j)) {
            if (L->mode == ON || L->mode == LEAVING) { lost(); return; }
            heap_caps_free(L->renew); L->renew = NULL;      // (someone new, then, and a code of theirs)
            if (L->mode == WAITING) { L->mode = ASKING; L->code[0] = 0; ver++; }
            return;
        }
        if (s != 200) break;
        const cJSON *renew = cJSON_GetObjectItemCaseSensitive(j, "refresh_token");
        const bool other = cJSON_IsString(renew) && strcmp(renew->valuestring, L->renew);
        if (!take_token(j, "id_token", "refresh_token", "expires_in")) break;
        if (L->mode == ON && other) fig_store_put(&KEPT, "renew", L->renew, (int)strlen(L->renew) + 1);
        return;
    }
    case S_CODE:
        if (s == 200) { L->mode = WAITING; L->codeEnd = fig_now() + CODE_S; L->next = fig_now() + PEEK_S; ver++; return; }
        L->code[0] = 0;
        if ((s == 403 || s == 409) && ++L->codes < CODE_TRIES) return;      // (there is one like it: another)
        break;
    case S_LOOK: {
        const cJSON *p = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(j, "fields"), "panel"), "stringValue");
        if (L->mode == WAITING) {                           // (whatever else it says, or nothing: it is asked again while there is time)
            const double t = fig_now();
            if (s == 200 && cJSON_IsString(p) && panel_ok(p->valuestring)) { memcpy(L->panel, p->valuestring, LINK_ID + 1); joined(); return; }
            if (s == 404 && t >= L->codeEnd) { code_over(); return; }
            L->next = t + (t < L->codeEnd - CODE_S + PEEK_SOON_S ? PEEK_S : PEEK_LONG_S);
            return;
        }
        if (s == 404) { lost(); return; }
        L->round = false;                                   // (it is there, so what was sent is what they won't have: not that again)
        break;
    }
    case S_SEND:
        if (s == 200) {
            L->fails = 0; L->next = 0; L->last = fig_now();
            if (L->telling && L->keyTold != L->keyGoing) {
                L->keyTold = L->keyGoing;
                if (L->keyTold == L->keyVer && !L->key[0]) fig_store_delete(&KEPT, "key");
            }
            if (L->telling) { L->events = L->events2; L->values = L->values2; L->due = L->keyTold != L->keyVer || L->asked >= L->going ? L->last + ASKED_DUE_S : 1e30; L->seen--; }        // (looked at again: it may have changed since)
            if (L->round && (L->cursor = L->to) >= L->things * NWHAT * PARTS) round_over();
            sentAt = fig__clock_known() ? (long long)time(NULL) : 0;
            because(NULL);
            ver++;
            return;
        }
        if (s == 403 || s == 404) { if (ask_look()) return; }
        if (s == 400) { ESP_LOGE(TAG, "refused: %.160s", r->body ? r->body : ""); L->round = false; }
        break;
    case S_LEAVE: unkey(); quit(); because(NULL); return;
    case S_KEY:                                             // (not the panel's failure: what is sent there goes on)
        if (s == 200) { L->keyed = true; L->earNext = 0; return; }
        if (s == 401) { heap_caps_free(L->token); L->token = NULL; }
        ear_later();
        return;
    }
    failed(s ? FIG_ERR_NETWORK : r->error);
}

// ----- the frame -----

static volatile bool want;                // the console's, done by the frame
static void cmd_link(const char *a, const char *b) { (void)a; (void)b; want = true; }
static void say(void)
{
    if (!L) { printf("@OK link: none%s%s\n", why ? ", " : "", why ? why : ""); return; }
    const double t = fig_now();
    static const char *const EAR[] = { "shut", "opening", "open" };
    printf("@OK link: %s %s, control %s, %s, token %s, sent %d s ago, next in %d s, history %s to slot %u hour %u, %d failed%s%s\n", ((const char *const[]){ "not in", "asking", "showing a code", "to", "leaving" })[L->mode], L->mode == ON ? L->panel : "", L->key[0] ? EAR[L->ear] : "off",
           L->job ? "asking" : "waiting", L->token && t < L->tokenEnd ? "good" : "none", L->last > 0 ? (int)(t - L->last) : -1, (int)(fmin(fmax(L->next, fmin(L->due, L->last + BEAT_S)), t + 9999) - t),
           L->round ? "going" : "sent", (unsigned)L->sentSlot, (unsigned)L->sentHour, L->fails, why ? ", " : "", why ? why : "");
}
/// The list changed: when that is to go.
static void look(double t)
{
    uint32_t e, v;
    if (L->seen == fig_things_version()) return;
    L->seen = fig_things_version();
    sums(&e, &v);
    if (e != L->events) L->due = fmin(L->due, L->asked > 0 && t < L->asked + ASKED_S ? fmax(t + ASKED_DUE_S, L->last + ASKED_GAP_S) : fmax(t + EVENT_S, L->last + EVENT_GAP_S));
    else if (v != L->values) L->due = fmin(L->due, fmax(t + VALUE_S, L->last + VALUE_GAP_S));
}
double link_frame(void)
{
    if (want) { want = false; say(); }
    if (!L || L->mode == IDLE) return 1e30;
    const double t = fig_now();
    double when = t, ear = 1e30;
    if (L->mode == WAITING) {
        if (!L->job && t > L->codeEnd + CODE_LATE_S) { code_over(); return 1e30; }      // (no answer in all that time)
        when = L->next;
    }
    if (L->mode == ON) {
        look(t);
        when = fmin(L->due, L->last > 0 ? L->last + BEAT_S : 0);
        if (L->ear != EAR_SHUT && !fig_http_online()) ear_later();            // (its connection may be gone and not know it for a minute)
        if (L->key[0] && L->ear == EAR_SHUT) ear = L->earNext;
        if (hist_days() && fig__clock_known()) {
            const time_t now = time(NULL);
            const uint32_t slot = (uint32_t)(now / HIST_SLOT_S);
            const int in = (int)(now % HIST_SLOT_S);
            const bool turn = slot != L->slot && in >= SETTLE_S && (!L->slot || slot % 3 == 0 || slot - L->slot > 3 || slot < L->slot || fig_things_count() <= MANY);
            const bool ready = turn && !L->job && hist_settled();
            if (ready) {
                L->slot = slot; L->round = true; L->cursor = 0; L->things = fig_things_count();
                L->due = t;                                 // (with the devices: the page says from when they are)
            }
            when = fmin(when, L->round ? t : t + (turn && !ready ? AGAIN_S : in < SETTLE_S ? SETTLE_S - in : HIST_SLOT_S + SETTLE_S - in));
        }
        when = fmin(fmax(when, L->next), ear);              // (the ear has a pace of its own: Firestore may say no until tomorrow)
    }
    if (L->job || t < when) return L->job ? 1e30 : when;
    if (L->mode == LEAVING && !L->renew) { quit(); return 1e30; }
    if (fig_nav_moving()) return t;                         // (a transition first)
    if (!fig_http_online()) {
        if (L->mode == ON) { because(TRN("No Wi-Fi")); return t + 30; }
        if (L->mode == WAITING) return L->next = t + PEEK_LONG_S;              // (it may come back before the code's time is over)
        failed(FIG_ERR_OFFLINE);
        return 1e30;
    }
    bool ok, none = false;
    if (!L->renew) ok = ask_signup();
    else if (!L->token || t >= L->tokenEnd) ok = ask_token();
    else if (L->mode == ASKING) ok = ask_code();
    else if (L->mode == WAITING) ok = ask_look();
    else if (L->mode == LEAVING) ok = ask_leave();
    else if (ear <= t) { if (!ear_open()) L->earNext = t + 30; return t; }
    else {
        ok = ask_send(t >= fmin(L->due, L->last > 0 ? L->last + BEAT_S : 0), &none);
        if (none) { round_over(); return t; }               // (nothing in it was new)
    }
    if (ok) return 1e30;
    if (L->mode == WAITING) return L->next = t + PEEK_LONG_S;
    if (L->mode != ON) { failed(FIG_ERR_NO_MEM); return 1e30; }
    L->next = t + 30;                                       // (no memory for it, or others are asking)
    L->earNext = fmax(L->earNext, L->next);
    return L->next;
}

// ----- the user's -----

bool link_start(void)
{
    if (L && (L->mode == ON || L->mode == WAITING)) return false;
    if (L && L->mode != IDLE) quit();                       // (one that was saying goodbye)
    if (!L) L = heap_caps_calloc(1, sizeof *L, MALLOC_CAP_SPIRAM);
    if (!L) return false;
    L->mode = ASKING; L->due = 1e30; L->next = 0; L->fails = 0; L->codes = 0;
    why = NULL; sentAt = 0; ver++;
    return true;
}
void link_end(void)
{
    if (!L) return;
    if (L->job) { fig_http_cancel(L->job); L->job = 0; }
    fig_store_clear(&KEPT);
    ear_shut();
    L->key[0] = 0;
    L->mode = LEAVING; L->next = 0;
    why = NULL; sentAt = 0; ver++;
}
void link_control_set(bool on)
{
    if (link_state() != LINK_ON || on == !!L->key[0]) return;
    if (on) rekey();
    else {
        ear_shut(); unkey(); L->key[0] = 0;
        fig_store_put(&KEPT, "key", "-", 2);                 // ("-": off, and the panel doesn't know yet)
        L->keyVer++;
        L->due = fig_now();
    }
    ver++;
}
void link_page_gone(void)
{
    if (L && L->mode == IDLE) quit();
    if (!L) because(NULL);
}
void link_init(void)
{
    char k[12] = "";
    int n = 0;
    fig_console_add("link", cmd_link);
    if (fig_store_get(&KEPT, "renew", NULL, 0, &n) == FIG_ERR_NOT_FOUND || n < 2 || n > RENEW_MAX) return;
    if (!(L = heap_caps_calloc(1, sizeof *L, MALLOC_CAP_SPIRAM)) || !(L->renew = heap_caps_calloc(1, (size_t)n + 1, MALLOC_CAP_SPIRAM)) ||
        fig_store_get(&KEPT, "renew", L->renew, n, NULL) || fig_store_get(&KEPT, "panel", L->panel, sizeof L->panel, NULL) || fig_store_get(&KEPT, "uid", L->uid, sizeof L->uid, NULL)) { quit(); return; }
    L->panel[LINK_ID] = L->uid[sizeof L->uid - 1] = 0;
    // (told again at each start: a cut may have come between the two)
    if (!fig_store_get(&KEPT, "key", L->key, sizeof L->key, &n)) { L->keyVer = 1; if (n != ORDER_KEY + 1 || strspn(L->key, "0123456789abcdef") != ORDER_KEY) L->key[0] = 0; }
    if (!fig_store_get(&KEPT, "hour", k, sizeof k - 1, NULL)) L->sentHour = (uint32_t)strtoul(k, NULL, 10);
    L->mode = ON;
    L->due = 1e30;
    L->next = fig_now() + 20;                               // (Wi-Fi, the time and what the devices say first)
}
#ifdef HOST
/// The simulator's power cut: what was only in memory is gone.
void link__forget(void) { quit(); why = NULL; sentAt = 0; }
#endif
