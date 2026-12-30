// See orders.h. An order is { i: the device, w: what of it, v: how much, k: the key, at: when (ms, the server's clock) }.
#include "orders.h"

#include <math.h>
#include <stdint.h>
#include <string.h>

#include "cJSON.h"
#include "esp_log.h"
#include "fig_things.h"

static const char *TAG = "orders";

typedef struct { const char *id; int what; float v; long long at; uint32_t sum; } order_t;
static uint32_t done[ORDERS_MAX];        // the last ones carried out, a sum each
static int ndone;

// (the page's words for them are link.c's, in what it sends: its add_things)
static const struct { char w[3]; int what; float lo, hi, by; } WHAT[] = {
    { "on", FIG_THING_ON, 0, 1, 1 }, { "lv", FIG_THING_LEVEL, 0, 100, 0.01f }, { "wm", FIG_THING_WARMTH, 0, 100, 0.01f },
    { "ps", FIG_THING_POSITION, 0, 100, 0.01f }, { "tg", FIG_THING_TARGET, 5, 30, 1 },
};

/// The same time for any key, so that how long it takes says nothing of it.
static bool same(const char *a, const char *b)
{
    unsigned d = 0;
    if (strlen(a) != ORDER_KEY || strlen(b) != ORDER_KEY) return false;
    for (int i = 0; i < ORDER_KEY; i++) d |= (unsigned)(a[i] ^ b[i]);
    return !d;
}
static uint32_t sum_of(const char *id, int what, float v, long long at)
{
    uint32_t h = 2166136261u;
    for (; *id; id++) h = (h ^ (uint8_t)*id) * 16777619u;
    const uint32_t more[] = { (uint32_t)what, (uint32_t)lroundf(v * 1000), (uint32_t)at, (uint32_t)(at >> 32) };
    for (int i = 0; i < 4; i++) for (int k = 0; k < 32; k += 8) h = (h ^ (more[i] >> k & 0xFF)) * 16777619u;
    return h ? h : 1;
}
static bool read_one(const cJSON *j, const char *key, long long now, order_t *o)
{
    const cJSON *i = cJSON_GetObjectItemCaseSensitive(j, "i"), *w = cJSON_GetObjectItemCaseSensitive(j, "w"), *v = cJSON_GetObjectItemCaseSensitive(j, "v"),
                *k = cJSON_GetObjectItemCaseSensitive(j, "k"), *at = cJSON_GetObjectItemCaseSensitive(j, "at");
    if (!cJSON_IsString(i) || !cJSON_IsString(w) || !cJSON_IsNumber(v) || !cJSON_IsString(k) || !cJSON_IsNumber(at)) return false;
    if (!same(k->valuestring, key)) return false;
    if (!(at->valuedouble > 0 && at->valuedouble < 1e14)) return false;
    o->at = (long long)at->valuedouble;
    const long long late = now - o->at / 1000;
    if (!now || late > ORDER_LATE_S || late < -ORDER_LATE_S) return false;
    for (int n = 0; n < (int)(sizeof WHAT / sizeof WHAT[0]); n++) {
        if (strcmp(w->valuestring, WHAT[n].w)) continue;
        if (!(v->valuedouble >= WHAT[n].lo && v->valuedouble <= WHAT[n].hi)) return false;
        o->id = i->valuestring; o->what = WHAT[n].what;
        o->v = o->what == FIG_THING_ON ? v->valuedouble >= 0.5 : (float)v->valuedouble * WHAT[n].by;
        o->sum = sum_of(o->id, o->what, o->v, o->at);
        return true;
    }
    return false;
}
/// No deeper than an order among others: the reader goes one call down for each { or [, and this one's stack is small.
static bool shallow(const char *s)
{
    int deep = 0;
    for (bool text = false; *s; s++) {
        if (*s == '\\' && text) { if (!*++s) return false; }
        else if (*s == '"') text = !text;
        else if (!text && (*s == '{' || *s == '[') && ++deep > 4) return false;
        else if (!text && (*s == '}' || *s == ']')) deep--;
    }
    return true;
}
int orders_heard(const char *event, const char *data, const char *key, long long now)
{
    order_t o[ORDERS_MAX];
    int n = 0;
    if ((strcmp(event, "put") && strcmp(event, "patch")) || !shallow(data)) return 0;
    cJSON *const j = cJSON_Parse(data);
    const cJSON *const path = cJSON_GetObjectItemCaseSensitive(j, "path"), *const what = cJSON_GetObjectItemCaseSensitive(j, "data");
    if (cJSON_IsString(path) && path->valuestring[0] == '/') {
        const cJSON *const over = !strcmp(path->valuestring, "/void") ? what : path->valuestring[1] ? NULL : cJSON_GetObjectItemCaseSensitive(what, "void");
        if (cJSON_IsString(over) && same(over->valuestring, key)) { cJSON_Delete(j); return ORDERS_VOID; }
        // one of them, or all those there are: an object, or a list when their places look like a list's
        if (path->valuestring[1]) { if (!strchr(path->valuestring + 1, '/') && read_one(what, key, now, &o[n])) n++; }
        else {
            const cJSON *c;
            cJSON_ArrayForEach(c, what) if (n < ORDERS_MAX && read_one(c, key, now, &o[n])) n++;
        }
    }
    int did = 0;
    for (int left = n; left > 0; left--) {                       // in the order they were given
        int k = -1;
        for (int i = 0; i < n; i++) if (o[i].id && (k < 0 || o[i].at < o[k].at)) k = i;
        bool again = false;
        for (int i = 0; i < ORDERS_MAX; i++) again |= done[i] == o[k].sum;
        if (!again) {
            done[ndone++ % ORDERS_MAX] = o[k].sum;
            const fig_err_t e = fig_thing_set(o[k].id, o[k].what, o[k].v);
            ESP_LOGI(TAG, "from the web: %d to %.2f: %s", o[k].what, (double)o[k].v, fig_err_str(e));
            did++;
        }
        o[k].id = NULL;
    }
    cJSON_Delete(j);
    return did;
}
void orders_forget(void) { memset(done, 0, sizeof done); ndone = 0; }
