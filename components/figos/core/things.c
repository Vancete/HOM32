// The home's things (fig_things.h): the list, kept in order, between the drivers that report and the apps that show it.
#include "fig_os.h"
#include "fig_things.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "esp_heap_caps.h"
#include "settings.h"

#define DRIVERS 4

static fig_thing_t *list;                    // grown 8 at a time (100 bytes each; there may be no PSRAM)
static int count, cap;
static uint32_t ver;
static const fig_things_driver_t *drivers[DRIVERS];

int fig_things_count(void) { return count; }
const fig_thing_t *fig_things_at(int i) { return i >= 0 && i < count ? &list[i] : NULL; }
uint32_t fig_things_version(void) { return ver; }
static int find(const char *id) { for (int i = 0; id && i < count; i++) if (!strcmp(list[i].id, id)) return i; return -1; }
const fig_thing_t *fig_thing(const char *id) { return fig_things_at(find(id)); }

/// Its settings key: "th" and a hash of its id (keys are 15 bytes at most). The value: its room, a tab, its name.
static void key_of(const char *id, char k[12])
{
    uint32_t h = 2166136261u;
    for (; *id; id++) h = (h ^ (uint8_t)*id) * 16777619u;
    snprintf(k, 12, "th%08x", (unsigned)h);
}
static void named(fig_thing_t *t)
{
    char k[12], v[64];
    key_of(t->id, k);
    if (!settings_get(k, v, sizeof v)) return;
    char *tab = strchr(v, '\t');
    if (!tab) return;
    *tab = 0;
    if (v[0]) snprintf(t->room, sizeof t->room, "%.19s", v);
    if (tab[1]) snprintf(t->name, sizeof t->name, "%.31s", tab + 1);
}

static int order(const fig_thing_t *a, const fig_thing_t *b)
{
    int d = !a->room[0] - !b->room[0];                           // (those with no room last)
    if (!d) d = strcasecmp(a->room, b->room);
    if (!d) d = (a->kind == FIG_THING_PLUG ? FIG_THING_LIGHT : a->kind) - (b->kind == FIG_THING_PLUG ? FIG_THING_LIGHT : b->kind);
    if (!d) d = strcasecmp(a->name, b->name);
    return d ? d : strcmp(a->id, b->id);
}
/// The one at i, where it belongs.
static void place(int i)
{
    const fig_thing_t t = list[i];
    while (i > 0 && order(&t, &list[i - 1]) < 0) { list[i] = list[i - 1]; i--; }
    while (i + 1 < count && order(&t, &list[i + 1]) > 0) { list[i] = list[i + 1]; i++; }
    list[i] = t;
}

void fig_things_driver(const fig_things_driver_t *d)
{
    for (int i = 0; i < DRIVERS; i++) {
        if (drivers[i] == d) return;
        if (!drivers[i]) { drivers[i] = d; ver++; return; }
    }
}

void fig_thing_report(const fig_things_driver_t *d, const fig_thing_t *t)
{
    if (!t || !t->id[0]) return;
    fig_thing_t n = *t;
    n.driver = d; n.seen = fig_now();
    named(&n);
    int i = find(t->id);
    if (i < 0) {
        if (count == FIG_THINGS_MAX) return;
        if (count == cap) {
            fig_thing_t *l = heap_caps_realloc(list, (cap + 8) * sizeof *l, MALLOC_CAP_SPIRAM);
            if (!l) return;
            list = l; cap += 8;
        }
        i = count++;
    }
    list[i] = n;
    place(i);
    ver++;
}
void fig_thing_gone(const char *id)
{
    const int i = find(id);
    if (i < 0) return;
    memmove(&list[i], &list[i + 1], (count - i - 1) * sizeof *list);
    count--; ver++;
}

fig_err_t fig_thing_set(const char *id, int what, float v)
{
    const int i = find(id);
    if (i < 0) return FIG_ERR_NOT_FOUND;
    fig_thing_t *t = &list[i];
    if (!(t->can & what) || !t->driver || !t->driver->set) return FIG_ERR_UNSUPPORTED;
    if (!t->reachable) return FIG_ERR_OFFLINE;
    char key[sizeof t->id];
    memcpy(key, t->id, sizeof key);
    // shown now: before the driver, whose own report may come from within the call and is the last word
    const fig_thing_t was = *t;
    switch (what) {
    case FIG_THING_ON: t->on = v > 0.5f; break;
    case FIG_THING_LEVEL: t->level = v; t->on = v > 0; break;
    case FIG_THING_WARMTH: t->warmth = v; break;
    case FIG_THING_POSITION: t->position = v; break;
    case FIG_THING_TARGET: t->target = v; break;
    default: return FIG_ERR_ARG;
    }
    ver++;
    const fig_err_t e = was.driver->set(key, what, v);
    if (e != FIG_OK) { const int k = find(key); if (k >= 0) list[k] = was; ver++; }
    return e;
}

void fig_thing_name(const char *id, const char *name, const char *room)
{
    const int i = find(id);
    if (i < 0) return;
    fig_thing_t *t = &list[i];
    if (name) snprintf(t->name, sizeof t->name, "%s", name);
    if (room) snprintf(t->room, sizeof t->room, "%s", room);
    char k[12], v[64];
    key_of(t->id, k);
    snprintf(v, sizeof v, "%s\t%s", t->room, t->name);
    settings_set(k, v);
    place(i);
    ver++;
}

fig_err_t fig_thing_forget(const char *id)
{
    const fig_thing_t *t = fig_thing(id);
    if (!t) return FIG_ERR_NOT_FOUND;
    if (!t->driver || !t->driver->forget) return FIG_ERR_UNSUPPORTED;
    char k[12], key[sizeof t->id];
    key_of(t->id, k);
    memcpy(key, t->id, sizeof key);
    const fig_err_t e = t->driver->forget(key);          // (it says fig_thing_gone, of all the device's things)
    if (e == FIG_OK) settings_set(k, "");
    return e;
}
bool fig_thing_about(const char *id, fig_thing_about_t *out)
{
    const fig_thing_t *t = fig_thing(id);
    memset(out, 0, sizeof *out);
    out->signal = -1;
    return t && t->driver && t->driver->about && t->driver->about(id, out);
}

bool fig_things_can_join(void) { for (int i = 0; i < DRIVERS; i++) if (drivers[i] && drivers[i]->join) return true; return false; }
fig_err_t fig_things_join(int seconds)
{
    fig_err_t e = FIG_ERR_UNSUPPORTED;
    for (int i = 0; i < DRIVERS; i++) {
        if (!drivers[i] || !drivers[i]->join) continue;
        const fig_err_t r = drivers[i]->join(seconds);
        if (e != FIG_OK) e = r;
    }
    return e;
}

const char *fig_thing_kind_name(int k)
{
    static const char *const K[] = { "Plug", "Light", "Blinds", "Thermostat", "Climate", "Door", "Motion sensor", "Leak sensor", "Smoke alarm", "Device" };
    return k >= 0 && k < (int)(sizeof K / sizeof K[0]) ? K[k] : "Device";
}
void fig_thing_words(const fig_thing_t *t, char *out, int n)
{
    const int pct = (int)lroundf((t->kind == FIG_THING_BLINDS ? t->position : t->level) * 100);
    if (!t->reachable) { snprintf(out, n, "Not answering"); return; }
    if (t->kind == FIG_THING_OTHER) { snprintf(out, n, "In the network"); return; }
    // what its words are made of, not heard since the hub started: a sensor on a battery says it when it next wakes
    static const uint16_t MAIN[] = { FIG_THING_ON, FIG_THING_ON, FIG_THING_POSITION, FIG_THING_TARGET, FIG_THING_TEMPERATURE | FIG_THING_HUMIDITY,
                                     FIG_THING_ACTIVE, FIG_THING_ACTIVE, FIG_THING_ACTIVE, FIG_THING_ACTIVE };
    if (t->kind < sizeof MAIN / sizeof MAIN[0] && !(t->has & MAIN[t->kind])) { snprintf(out, n, "Nothing heard yet"); return; }
    switch (t->kind) {
    case FIG_THING_LIGHT:
        if (t->on && t->has & FIG_THING_LEVEL) snprintf(out, n, "On, %d %%", pct < 1 ? 1 : pct);
        else snprintf(out, n, "%s", t->on ? "On" : "Off");
        break;
    case FIG_THING_PLUG:
        if (t->on && t->has & FIG_THING_POWER) snprintf(out, n, "On, %d W", (int)lroundf(t->power));
        else snprintf(out, n, "%s", t->on ? "On" : "Off");
        break;
    case FIG_THING_BLINDS:
        if (pct > 0 && pct < 100) snprintf(out, n, "%d %% open", pct);
        else snprintf(out, n, "%s", pct ? "Open" : "Closed");
        break;
    case FIG_THING_THERMOSTAT:
        if (t->has & FIG_THING_TEMPERATURE) snprintf(out, n, "%.1f\xC2\xB0, set to %.1f\xC2\xB0", t->temperature, t->target);
        else snprintf(out, n, "Set to %.1f\xC2\xB0", t->target);
        break;
    case FIG_THING_CLIMATE:
        if (!(t->has & FIG_THING_TEMPERATURE)) snprintf(out, n, "%d %% RH", (int)lroundf(t->humidity));
        else if (t->has & FIG_THING_HUMIDITY) snprintf(out, n, "%.1f\xC2\xB0, %d %% RH", t->temperature, (int)lroundf(t->humidity));
        else snprintf(out, n, "%.1f\xC2\xB0", t->temperature);
        break;
    case FIG_THING_DOOR: snprintf(out, n, "%s", t->active ? "Open" : "Closed"); break;
    case FIG_THING_MOTION: snprintf(out, n, "%s", t->active ? "Motion" : "No motion"); break;
    case FIG_THING_LEAK: snprintf(out, n, "%s", t->active ? "Water found" : "Dry"); break;
    case FIG_THING_SMOKE: snprintf(out, n, "%s", t->active ? "Smoke found" : "No smoke"); break;
    default: snprintf(out, n, "%s", "");
    }
}
int fig_thing_icon(const fig_thing_t *t)
{
    static const int16_t I[] = { FIG_ICON_OUTLET, FIG_ICON_LIGHTBULB, FIG_ICON_BLINDS, FIG_ICON_THERMOSTAT, FIG_ICON_THERMOSTAT,
                                 FIG_ICON_DOOR, FIG_ICON_MOTION, FIG_ICON_WATER_DROP, FIG_ICON_FOGGY, FIG_ICON_HUB };
    return t->kind < sizeof I / sizeof I[0] ? I[t->kind] : FIG_ICON_DEVICES;
}
