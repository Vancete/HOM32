// The devices of the hub's Zigbee network (zigbee.h): who they are, what they say and what they're asked, in the Zigbee
// Cluster Library's frames, over whatever carries them (zb_port.h). To the rest of figOS it's one driver of fig_things.h.
//
// A device's life here: it joins; it's asked for its endpoints, each one's clusters, and its maker and model; what it has
// makes one or more things of it (a double switch is two, a motion sensor with a thermometer is one); then each cluster is
// bound to the hub and told when to report, and read once. From there on it speaks for itself. All of it is kept on flash
// (fig_store.h, "zb/" and its address), so after a restart the hub knows its devices before it has heard them.
//
// A device that strays from the standard has a driver (drivers.h), which is laid over it here: d->k is what the device said of
// itself and stays so; kind_of, fn_of and got() are what the driver makes of it. Tuya's own protocol (cluster 0xEF00) is read
// for those whose driver says what its data points are.
//
// Everything a frame claims about its own length is checked: what comes in is whatever a radio within reach sent.
#include "zigbee.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "history.h"
#include "hub.h"
#include "zb_port.h"

static const char *TAG = "zigbee";

// ----- the clusters and commands used -----

enum { C_BASIC = 0x0000, C_POWER = 0x0001, C_ONOFF = 0x0006, C_LEVEL = 0x0008, C_TIME = 0x000A, C_OTA = 0x0019, C_CHECKIN = 0x0020, C_COVER = 0x0102,
       C_THERMO = 0x0201, C_COLOR = 0x0300, C_TEMP = 0x0402, C_HUMID = 0x0405, C_OCCUPIED = 0x0406, C_IAS = 0x0500, C_METER = 0x0702, C_ELECTRIC = 0x0B04,
       C_AQARA = 0xFCC0, C_TUYA = 0xEF00 };
enum { G_READ = 0x00, G_READ_RSP = 0x01, G_WRITE = 0x02, G_WRITE_RSP = 0x04, G_REPORTING = 0x06, G_REPORTING_RSP = 0x07, G_REPORT = 0x0A, G_DEFAULT_RSP = 0x0B };
enum { T_BOOL = 0x10, T_MAP8 = 0x18, T_U8 = 0x20, T_U16 = 0x21, T_U32 = 0x23, T_S16 = 0x29, T_S24 = 0x2A, T_S32 = 0x2B, T_ENUM16 = 0x31, T_UTC = 0xE2, T_IEEE = 0xF0 };

// ----- the devices -----

#define DEVS FIG_THINGS_MAX
#define METER_S 300                      // a counter of energy is read this often
#define SLOTS 4                          // endpoints with something of use, of one device
#define KEPT 1                           // the saved form's version

// a slot's .fn: FIG_THING_* and
#define F_IAS (1u << 15)                 // an alarm sensor (its zone type says of what)
#define F_METER (1u << 14)               // its power comes from the metering cluster

typedef struct {
    uint8_t ep, kind;
    uint16_t fn;
    uint16_t zone;                       // F_IAS: its zone type
    uint16_t mul, div;                   // power: W = value * mul / div
    uint16_t cool, warm;                 // a white light's ends, in mireds
} slot_t;
typedef struct {                         // on flash, as it is
    uint8_t ver, power, n, reserved;     // power: as the Basic cluster says it (3: a battery; 0: not known)
    uint16_t nwk, reserved2;
    uint64_t ieee;
    slot_t s[SLOTS];
    char maker[26], model[34];
} kept_t;

enum { AT_WAIT, AT_ENDPOINTS, AT_CLUSTERS, AT_BASIC, AT_SETUP, AT_REFRESH, AT_READY };
typedef struct {
    kept_t k;
    uint8_t at, i;                       // what it's being asked, and which of those
    uint8_t tries, fails;
    uint8_t n, eps[8];                   // its endpoints, while they're gone through
    uint8_t lqi;
    bool fresh, asked, reach, failed;    // it came while the pairing page is open; a question is out; it answers; it said nothing
    bool stale;                          // known from flash, and its values not read since
    bool lit;                            // it's on, as far as was said or asked (for one whose driver sets its brightness apart)
    uint8_t untold;                      // a driver came after it did: how often it's still tried to tell it, once it's awake
    uint8_t rounds;                      // … how often one on a battery was asked for them, and when it is again
    double again;
    uint16_t sentTo;                     // the cluster the question was about
    const drv_t *drv;                    // its driver, or NULL
    double due, heard, back, still;      // the next step or its giving up; its last word; a value to read again; a motion's end
    uint8_t backSlot;
    uint16_t backWhat;
    uint8_t meters;                      // its slots that count energy, a bit each
    uint8_t unit;                        // their counters', as the device says them: 0 is kWh
    bool scaled;                         // … and it has been asked how they count
    uint32_t emul, ediv;                 // kWh = counter * emul / ediv; 0: not said
    double meterAt;                      // when they are read again
} device_t;

static device_t *D[DEVS];
static int nd;
static zb_net_t net;
static uint32_t ver;
static uint8_t seq;
static int openFor;                      // seconds asked for while there is no network yet
static const fig_things_driver_t ZIGBEE;

const zb_net_t *zb_net(void) { return &net; }
uint32_t zb_version(void) { return ver; }

static device_t *by_ieee(uint64_t ieee) { for (int i = 0; ieee && i < nd; i++) if (D[i]->k.ieee == ieee) return D[i]; return NULL; }
static device_t *by_nwk(uint16_t nwk) { for (int i = 0; i < nd; i++) if (D[i]->k.nwk == nwk) return D[i]; return NULL; }

static void hex16(uint64_t v, char *o) { for (int i = 0; i < 16; i++) o[i] = "0123456789abcdef"[v >> (60 - 4 * i) & 15]; o[16] = 0; }
static bool unhex16(const char *s, uint64_t *v)
{
    *v = 0;
    for (int i = 0; i < 16; i++) {
        const char c = s[i];
        const int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
        if (d < 0) return false;
        *v = *v << 4 | (unsigned)d;
    }
    return true;
}

// ----- on flash -----

static void key_of(uint64_t ieee, char k[24]) { memcpy(k, "zb/", 3); hex16(ieee, k + 3); }
static void save(const device_t *d)
{
    char k[24];
    key_of(d->k.ieee, k);
    const fig_err_t e = fig_store_put(&HUB_APP, k, &d->k, sizeof d->k);
    if (e) ESP_LOGW(TAG, "a device not saved: %s", fig_err_str(e));
}
static void drop(device_t *d);
static device_t *add(uint64_t ieee, uint16_t nwk)
{
    for (int i = 0; i < nd && nd == DEVS; i++) if (D[i]->failed && !D[i]->k.n) drop(D[i]);     // (one that came and never answered gives its place up)
    if (nd == DEVS) return NULL;
    device_t *d = heap_caps_calloc(1, sizeof *d, MALLOC_CAP_SPIRAM);
    if (!d) return NULL;
    d->k.ver = KEPT; d->k.ieee = ieee; d->k.nwk = nwk;
    D[nd++] = d;
    net.devices = nd; ver++;
    return d;
}
static void drop(device_t *d)
{
    int i = 0;
    while (i < nd && D[i] != d) i++;
    if (i == nd) return;
    memmove(&D[i], &D[i + 1], (nd - i - 1) * sizeof D[0]);
    nd--;
    heap_caps_free(d);
    net.devices = nd; ver++;
}

// ----- its driver's say (drivers.h) -----

/// What slot s is.
static int kind_of(const device_t *d, int s)
{
    const int k = d->k.s[s].kind;
    if (!d->drv || k != d->k.s[0].kind) return k;             // (a double switch's two are both what the file says)
    return d->drv->kind >= 0 ? d->drv->kind : k == FIG_THING_OTHER && !s ? d->drv->guess : k;
}
/// What it has by the standard, but for what its driver brings from elsewhere or doesn't want.
static uint16_t fn_of(const device_t *d, int s)
{
    const uint16_t fn = d->k.s[s].fn, gone = d->drv ? d->drv->given | d->drv->off : 0;
    return gone & FIG_THING_POWER ? fn & ~(gone | F_METER) : fn & ~gone;
}
/// The rule for a value: of the standard's (from DRV_STD), or the one it's set through (from DRV_DP: either kind).
static const drv_rule_t *rule_for(const device_t *d, int from, uint16_t what)
{
    for (int i = 0; d->drv && i < d->drv->n; i++) {
        const drv_rule_t *r = &d->drv->r[i];
        if (r->what == what && (from == DRV_STD ? r->from == DRV_STD : r->write)) return r;
    }
    return NULL;
}
static float percent(uint16_t what) { return what & (FIG_THING_LEVEL | FIG_THING_WARMTH | FIG_THING_POSITION) ? 100 : 1; }   // (a file counts these to 100, a thing to 1)
/// A value turned round (its own inverse), and within its limits.
static float turned(uint16_t what, bool invert, float v)
{
    const float top = what & (FIG_THING_ON | FIG_THING_ACTIVE | FIG_THING_LEVEL | FIG_THING_WARMTH | FIG_THING_POSITION) ? 1 : what & (FIG_THING_HUMIDITY | FIG_THING_BATTERY) ? 100 : 0;
    if (what & (FIG_THING_ON | FIG_THING_ACTIVE)) v = v != 0;
    if (invert) v = top - v;
    return !top ? (v < -1e6f ? -1e6f : v > 1e6f ? 1e6f : v) : v < 0 ? 0 : v > top ? top : v;
}

// ----- its things -----

/// The slot whose thing shows what slot s has: a switch, a light or a blind is its own; what only measures belongs to the
/// device's first acting one, or all of it together is one sensor.
static int owner(const device_t *d, int s)
{
    if (kind_of(d, s) <= FIG_THING_THERMOSTAT) return s;
    for (int i = 0; i < d->k.n; i++) if (kind_of(d, i) <= FIG_THING_THERMOSTAT) return i;
    return 0;
}
static void id_of(const device_t *d, int s, char out[24])
{
    memcpy(out, "zb:", 3);
    hex16(d->k.ieee, out + 3);
    if (s && owner(d, 0) != s) snprintf(out + 19, 5, "-%d", d->k.s[s].ep);
}
static device_t *of_id(const char *id, int *slot)
{
    uint64_t ieee;
    if (strncmp(id, "zb:", 3) || strlen(id) < 19 || !unhex16(id + 3, &ieee)) return NULL;
    device_t *d = by_ieee(ieee);
    for (int s = 0; d && s < d->k.n; s++) {
        char k[24];
        id_of(d, s, k);
        if (owner(d, s) == s && !strcmp(k, id)) { *slot = s; return d; }
    }
    return NULL;
}
/// Slot s's thing as the list has it now, or a new one.
static void thing_of(const device_t *d, int s, fig_thing_t *t)
{
    char id[24];
    id_of(d, s, id);
    const fig_thing_t *now = fig_thing(id);
    if (now) *t = *now;
    else { memset(t, 0, sizeof *t); snprintf(t->id, sizeof t->id, "%s", id); }
    int kind = kind_of(d, s);
    if (kind > FIG_THING_THERMOSTAT && !(d->drv && d->drv->kind >= 0))      // of several sensors in one, the one that raises an alarm names it
        for (int i = 0; i < d->k.n; i++) { const int o = kind_of(d, i); if (o != FIG_THING_OTHER && (kind == FIG_THING_OTHER || o > kind)) kind = o; }
    if (!now || (t->kind != kind && !strcmp(t->name, fig_thing_kind_name(t->kind)))) snprintf(t->name, sizeof t->name, "%s", fig_thing_kind_name(kind));
    t->kind = (uint8_t)kind;
    t->can = fn_of(d, s) & (FIG_THING_ON | FIG_THING_LEVEL | FIG_THING_WARMTH | FIG_THING_POSITION | FIG_THING_TARGET);
    if (d->drv && s == owner(d, 0)) t->can |= d->drv->write;
    t->reachable = d->reach;
}
static void show(const device_t *d)
{
    for (int s = 0; s < d->k.n; s++) {
        if (owner(d, s) != s) continue;
        fig_thing_t t;
        thing_of(d, s, &t);
        fig_thing_report(&ZIGBEE, &t);
    }
    ver++;
}
/// Named apart from those there are, once, when it's new ("Light 2").
static void name_it(const device_t *d)
{
    for (int s = 0; s < d->k.n; s++) {
        if (owner(d, s) != s) continue;
        char id[24], name[32];
        id_of(d, s, id);
        const fig_thing_t *t = fig_thing(id);
        if (!t || strcmp(t->name, fig_thing_kind_name(t->kind))) continue;       // (it was here before: its name is back)
        for (int n = 1; n < 99; n++) {
            snprintf(name, sizeof name, n > 1 ? "%s %d" : "%s", fig_thing_kind_name(t->kind), n);
            bool taken = false;
            for (int i = 0; i < fig_things_count(); i++) { const fig_thing_t *o = fig_things_at(i); taken |= o != t && !strcmp(o->name, name); }
            if (!taken) { if (n > 1) fig_thing_name(id, name, NULL); break; }
        }
    }
}

// ----- sending -----

static void put16(uint8_t **p, uint16_t v) { *(*p)++ = (uint8_t)v; *(*p)++ = v >> 8; }
static void put32(uint8_t **p, uint32_t v) { put16(p, (uint16_t)v); put16(p, v >> 16); }
/// A frame to the device: a command of a cluster (own true) or one every cluster has.
static fig_err_t send(device_t *d, uint8_t ep, uint16_t cluster, bool own, uint8_t cmd, const uint8_t *body, int n)
{
    uint8_t f[ZB_DATA_MAX];
    if (n + 3 > (int)sizeof f) return FIG_ERR_TOO_BIG;
    f[0] = own ? 0x01 : 0x10; f[1] = ++seq; f[2] = cmd;    // (its own commands are answered: a refusal is a word too)
    if (n) memcpy(f + 3, body, n);
    return zbp_send(d->k.nwk, ep, cluster, f, n + 3);
}
/// A global command about an attribute of a maker's own (maker 0: of the standard's).
static fig_err_t send_maker(device_t *d, uint8_t ep, uint16_t cluster, uint16_t maker, uint8_t cmd, const uint8_t *body, int n)
{
    uint8_t f[5 + 16];
    if (!maker) return send(d, ep, cluster, false, cmd, body, n);
    if (n > 16) return FIG_ERR_TOO_BIG;
    f[0] = 0x14; f[1] = (uint8_t)maker; f[2] = maker >> 8; f[3] = ++seq; f[4] = cmd;
    memcpy(f + 5, body, n);
    return zbp_send(d->k.nwk, ep, cluster, f, n + 5);
}
/// ATTRIBUTE TYPE VALUE, as a write has it.
static int typed(uint8_t *b, uint16_t attr, uint8_t type, int32_t v)
{
    const int n = type == 0x10 || type == 0x18 || type == 0x20 || type == 0x28 || type == 0x30 ? 1 : type == 0x23 || type == 0x2B ? 4 : 2;
    uint8_t *p = b;
    put16(&p, attr); *p++ = type;
    for (int i = 0; i < n; i++) *p++ = (uint8_t)((uint32_t)v >> (8 * i));
    return (int)(p - b);
}
/// An answer to its frame `seqno`: to = 0 for the global ones, 1 a cluster's own command.
static void answer(device_t *d, uint8_t ep, uint16_t cluster, bool own, bool toServer, uint8_t seqno, uint8_t cmd, const uint8_t *body, int n)
{
    uint8_t f[ZB_DATA_MAX];
    if (n + 3 > (int)sizeof f) return;
    f[0] = (own ? 0x01 : 0x00) | (toServer ? 0 : 0x08) | 0x10; f[1] = seqno; f[2] = cmd;
    if (n) memcpy(f + 3, body, n);
    zbp_send(d->k.nwk, ep, cluster, f, n + 3);
}
static fig_err_t read_attrs(device_t *d, uint8_t ep, uint16_t cluster, const uint16_t *a, int n)
{
    uint8_t b[24], *p = b;
    for (int i = 0; i < n && i < 12; i++) put16(&p, a[i]);
    return send(d, ep, cluster, false, G_READ, b, (int)(p - b));
}

// ----- what each cluster gives: how it's read, how it reports -----

typedef struct { uint16_t cluster, attr, fn; uint8_t type; uint16_t min, max, change; } value_t;
static const value_t VALUES[] = {
    { C_ONOFF, 0x0000, FIG_THING_ON, T_BOOL, 0, 600, 0 },
    { C_LEVEL, 0x0000, FIG_THING_LEVEL, T_U8, 1, 3600, 1 },
    { C_COLOR, 0x0007, FIG_THING_WARMTH, T_U16, 1, 3600, 5 },
    { C_COVER, 0x0008, FIG_THING_POSITION, T_U8, 1, 3600, 1 },
    { C_THERMO, 0x0000, FIG_THING_TARGET, T_S16, 10, 3600, 10 },            // (its thermometer)
    { C_THERMO, 0x0012, FIG_THING_TARGET, T_S16, 1, 3600, 10 },
    { C_TEMP, 0x0000, FIG_THING_TEMPERATURE, T_S16, 10, 3600, 10 },
    { C_HUMID, 0x0000, FIG_THING_HUMIDITY, T_U16, 10, 3600, 100 },
    { C_OCCUPIED, 0x0000, FIG_THING_ACTIVE, T_MAP8, 0, 3600, 0 },
    { C_ELECTRIC, 0x050B, FIG_THING_POWER, T_S16, 10, 600, 5 },
    { C_METER, 0x0400, F_METER, T_S24, 10, 600, 5 },
    { C_POWER, 0x0021, FIG_THING_BATTERY, T_U8, 3600, 43200, 2 },
};
#define NVALUES (int)(sizeof VALUES / sizeof VALUES[0])

// Setting a device up is a row of steps for each of its slots; those it has no use for are passed over:
//   an alarm sensor: where to send its alarms (our address), "you're enrolled", what it watches
//   power: its scale     a white light: its ends     then for each value: bind its cluster, how to report, read it
//   one that measures power: its counter of energy, for those that have one (then it's read every METER_S)
//   and what its driver says, once: what it must be told as it joins     its own attributes: bind, read     Tuya's: say it all
enum { S_CIE, S_ENROLL, S_ZONE, S_SCALE, S_WHITE, S_VALUES, S_ENERGY = S_VALUES + 3 * NVALUES, S_JOIN, S_ATTR = S_JOIN + DRV_JOINS, S_TUYA = S_ATTR + 2 * DRV_ATTRS, NSTEPS };
static bool binds(int step) { return step >= S_ATTR ? step < S_TUYA && !((step - S_ATTR) & 1) : step >= S_VALUES && step < S_ENERGY && !((step - S_VALUES) % 3); }

/// The driver's steps: the n-th of its rules of a sort.
static const drv_rule_t *nth(const drv_t *v, int from, int n) { for (int i = 0; i < v->n; i++) if (v->r[i].from == from && !n--) return &v->r[i]; return NULL; }
static bool driver_step(device_t *d, int step, bool readsOnly)
{
    const uint8_t ep = d->k.s[0].ep;
    const drv_rule_t *r;
    uint8_t b[8];
    if (step == S_TUYA) {
        if (!nth(d->drv, DRV_DP, 0)) return false;
        d->sentTo = C_TUYA;
        return send(d, ep, C_TUYA, true, 0x03, NULL, 0) == FIG_OK;
    }
    const bool join = step < S_ATTR;
    if (!(r = nth(d->drv, join ? DRV_JOIN : DRV_ATTR, join ? step - S_JOIN : (step - S_ATTR) / 2)) || (readsOnly && (join || binds(step)))) return false;
    d->sentTo = r->cluster;
    if (join) return send_maker(d, ep, r->cluster, r->maker, G_WRITE, b, typed(b, r->attr, r->type, r->n)) == FIG_OK;
    if (binds(step)) return zbp_bind(d->k.ieee, d->k.nwk, ep, r->cluster) == FIG_OK;
    b[0] = (uint8_t)r->attr; b[1] = r->attr >> 8;
    return send_maker(d, ep, r->cluster, r->maker, G_READ, b, 2) == FIG_OK;
}

/// Step `step` of slot s: true when it asked something (d->sentTo: about which cluster).
static bool setup_step(device_t *d, int s, int step, bool readsOnly)
{
    const slot_t *k = &d->k.s[s];
    uint8_t b[24], *p = b;
    const uint16_t fn = fn_of(d, s);
    fig_err_t e;
    if (step >= S_JOIN) return d->drv && !s && driver_step(d, step, readsOnly);
    switch (step) {
    case S_CIE: {
        if (readsOnly || !(k->fn & F_IAS)) return false;
        const uint64_t me = zbp_ieee();
        put16(&p, 0x0010); *p++ = T_IEEE;
        for (int i = 0; i < 8; i++) *p++ = (uint8_t)(me >> (8 * i));
        d->sentTo = C_IAS;
        return send(d, k->ep, C_IAS, false, G_WRITE, b, (int)(p - b)) == FIG_OK;
    }
    case S_ENROLL:                                          // (unasked: those that wait to be asked first ask below, in heard_ias)
        if (readsOnly || !(k->fn & F_IAS)) return false;
        b[0] = 0; b[1] = (uint8_t)(s + 1);
        d->sentTo = C_IAS;
        return send(d, k->ep, C_IAS, true, 0x00, b, 2) == FIG_OK;
    case S_ZONE:
        if (!(k->fn & F_IAS)) return false;
        d->sentTo = C_IAS;
        return read_attrs(d, k->ep, C_IAS, (const uint16_t[]){ 0x0001, 0x0002 }, 2) == FIG_OK;
    case S_SCALE: {
        if (readsOnly || !(fn & (FIG_THING_POWER | F_METER))) return false;
        const bool m = fn & F_METER;
        d->sentTo = m ? C_METER : C_ELECTRIC;
        return read_attrs(d, k->ep, d->sentTo, m ? (const uint16_t[]){ 0x0301, 0x0302 } : (const uint16_t[]){ 0x0604, 0x0605 }, 2) == FIG_OK;
    }
    case S_WHITE:
        if (readsOnly || !(fn & FIG_THING_WARMTH)) return false;
        d->sentTo = C_COLOR;
        return read_attrs(d, k->ep, C_COLOR, (const uint16_t[]){ 0x400B, 0x400C }, 2) == FIG_OK;
    case S_ENERGY:                                          // (after a restart too: what it has isn't kept. Its unit and scale come first in the answer)
        if (!(k->fn & (FIG_THING_POWER | F_METER)) || (d->drv && (d->drv->given | d->drv->off) & FIG_THING_ENERGY)) return false;
        d->sentTo = C_METER;
        return read_attrs(d, k->ep, C_METER, (const uint16_t[]){ 0x0300, 0x0301, 0x0302, 0x0000 }, 4) == FIG_OK;
    }
    const int v = (step - S_VALUES) / 3, op = (step - S_VALUES) % 3;
    if (v < 0 || v >= NVALUES || !(fn & VALUES[v].fn) || (readsOnly && op < 2)) return false;
    const value_t *w = &VALUES[v];
    d->sentTo = w->cluster;
    if (op == 0) {
        if (v && VALUES[v - 1].cluster == w->cluster) return false;            // (bound just before)
        return zbp_bind(d->k.ieee, d->k.nwk, k->ep, w->cluster) == FIG_OK;
    }
    if (op == 1) {
        *p++ = 0; put16(&p, w->attr); *p++ = w->type; put16(&p, w->min); put16(&p, w->max);
        if (w->type == T_U8) *p++ = (uint8_t)w->change;
        else if (w->type == T_U16 || w->type == T_S16) put16(&p, w->change);
        else if (w->type == T_S24) { put16(&p, w->change); *p++ = 0; }
        e = send(d, k->ep, w->cluster, false, G_REPORTING, b, (int)(p - b));
    } else {
        const uint16_t a[2] = { w->attr, 0x0020 };
        e = read_attrs(d, k->ep, w->cluster, a, w->cluster == C_POWER ? 2 : 1);  // (a battery's volts where it has no percent)
    }
    return e == FIG_OK;
}

// ----- the questions a new device is asked -----

static bool sleepy(const device_t *d) { return d->k.power == 3 || d->k.power == 0; }
static void next(device_t *d, int at, double in) { d->at = (uint8_t)at; d->i = 0; d->tries = 0; d->asked = false; d->due = fig_now() + in; ver++; }
static void begin(device_t *d, double in) { d->failed = false; next(d, AT_WAIT, in); }
static int first(const device_t *d) { return d->untold ? AT_SETUP : AT_REFRESH; }      // what one that's known is asked: all of it when its driver is new

static void finish(device_t *d)
{
    const bool was = d->at == AT_REFRESH;
    next(d, AT_READY, 0);
    d->due = 0;
    if (was) return;
    d->untold = 0;
    for (int s = 0; s < d->k.n; s++) if (d->k.s[s].fn & F_IAS && d->k.s[s].kind == FIG_THING_OTHER) d->k.s[s].kind = FIG_THING_DOOR;
    d->reach = true;
    show(d); name_it(d); save(d);
    ESP_LOGI(TAG, "%s %s: ready, %d of its endpoints in use", d->k.maker, d->k.model, d->k.n);
}
/// The next question out, or this part done.
static void ask(device_t *d)
{
    static const uint16_t WHO[] = { 0x0004, 0x0000, 0x0001, 0x0005, 0x0007, 0xFFFE };   // (read in this order some of Tuya's begin to report)
    const double t = fig_now();
    d->asked = true;
    d->due = t + 5;
    switch (d->at) {
    case AT_WAIT: next(d, AT_ENDPOINTS, 0); ask(d); return;
    case AT_ENDPOINTS: zbp_endpoints(d->k.nwk); return;
    case AT_CLUSTERS:
        if (d->i < d->n) { zbp_clusters(d->k.nwk, d->eps[d->i]); return; }
        next(d, AT_BASIC, 0); ask(d);
        return;
    case AT_BASIC: d->sentTo = C_BASIC; read_attrs(d, d->n ? d->eps[0] : 1, C_BASIC, WHO, 6); return;
    case AT_SETUP: case AT_REFRESH:
        while (d->i < d->k.n * NSTEPS) {
            if (setup_step(d, d->i / NSTEPS, d->i % NSTEPS, d->at == AT_REFRESH)) return;
            d->i++;
        }
        d->stale = false;
        finish(d);
        return;
    default: d->due = 0;
    }
}
/// The question was answered.
static void answered(device_t *d)
{
    if (!d->asked) return;
    switch (d->at) {
    case AT_ENDPOINTS: next(d, AT_CLUSTERS, 0); break;
    case AT_CLUSTERS: case AT_SETUP: case AT_REFRESH: d->i++; d->tries = 0; d->asked = false; d->due = fig_now(); ver++; break;
    case AT_BASIC:                                            // (one with nothing of use has a slot too: it's here, a driver may say what it is, and it can be removed)
        if (!d->k.n) { d->k.n = 1; d->k.s[0] = (slot_t){ .ep = d->n ? d->eps[0] : 1, .kind = FIG_THING_OTHER, .mul = 1, .div = 1 }; }
        d->drv = drv_for(d->k.maker, d->k.model);
        show(d); next(d, AT_SETUP, 0);
        break;
    default: break;
    }
}
/// It wasn't, in time.
static void unanswered(device_t *d)
{
    const int most = d->at == AT_ENDPOINTS ? 6 : d->at == AT_CLUSTERS ? 4 : 2;
    if (++d->tries < most) { d->asked = false; ask(d); return; }
    if (d->at == AT_ENDPOINTS) {
        // it came and went silent: tried again when it next says something
        ESP_LOGW(TAG, "a new device doesn't answer");
        d->failed = true;
        next(d, AT_READY, 0); d->due = 0;
        return;
    }
    if (d->at == AT_SETUP && d->untold && sleepy(d)) {       // it went back to sleep: from the start when it next speaks
        d->untold--;
        next(d, AT_READY, 0); d->due = 0; d->stale = true;
        return;
    }
    if (d->at == AT_REFRESH && d->i % NSTEPS < S_ENERGY) { if (d->reach && !sleepy(d)) { d->reach = false; show(d); } finish(d); return; }   // (mains and silent: it's off at the wall)
    answered(d);                                             // without it, then
}

// ----- what it is, from its clusters -----

static bool lamp(uint16_t device)
{
    return device == 0x0100 || device == 0x0101 || device == 0x0102 || device == 0x010C || device == 0x010D || device == 0x0200 || device == 0x0210 || device == 0x0220;
}
static void slot_from(device_t *d, uint8_t ep, uint16_t device, const uint8_t *in, int n)
{
    slot_t s = { .ep = ep, .kind = FIG_THING_OTHER, .mul = 1, .div = 1, .cool = 153, .warm = 454 };
    bool color = false;
    for (int i = 0; i + 1 < n; i += 2) {
        switch (in[i] | in[i + 1] << 8) {
        case C_ONOFF: s.fn |= FIG_THING_ON; break;
        case C_LEVEL: s.fn |= FIG_THING_LEVEL; break;
        case C_COLOR: color = true; break;
        case C_COVER: s.fn |= FIG_THING_POSITION; break;
        case C_THERMO: s.fn |= FIG_THING_TARGET; break;
        case C_TEMP: s.fn |= FIG_THING_TEMPERATURE; break;
        case C_HUMID: s.fn |= FIG_THING_HUMIDITY; break;
        case C_OCCUPIED: s.fn |= FIG_THING_ACTIVE; break;
        case C_ELECTRIC: s.fn |= FIG_THING_POWER; break;
        case C_METER: s.fn |= F_METER; break;
        case C_POWER: s.fn |= FIG_THING_BATTERY; break;
        case C_IAS: s.fn |= F_IAS; break;
        }
    }
    if (s.fn & FIG_THING_POWER) s.fn &= ~F_METER;            // (one of the two is enough)
    if (s.fn & FIG_THING_POSITION) { s.kind = FIG_THING_BLINDS; s.fn &= ~(FIG_THING_ON | FIG_THING_LEVEL); }
    else if (s.fn & FIG_THING_TARGET) { s.kind = FIG_THING_THERMOSTAT; s.fn &= ~(FIG_THING_ON | FIG_THING_LEVEL); }
    else if (s.fn & FIG_THING_ON) {
        s.kind = lamp(device) || color ? FIG_THING_LIGHT : FIG_THING_PLUG;
        if (color && device != 0x0200) s.fn |= FIG_THING_WARMTH;
        if (s.kind == FIG_THING_PLUG) s.fn &= ~FIG_THING_LEVEL;
    } else {
        s.fn &= ~FIG_THING_LEVEL;
        if (s.fn & FIG_THING_ACTIVE) s.kind = FIG_THING_MOTION;
        else if (s.fn & (FIG_THING_TEMPERATURE | FIG_THING_HUMIDITY)) s.kind = FIG_THING_CLIMATE;
    }
    if (!s.fn || d->k.n == SLOTS) return;
    d->k.s[d->k.n++] = s;
}
static int zone_kind(uint16_t z)
{
    return z == 0x000D ? FIG_THING_MOTION : z == 0x0028 || z == 0x002B ? FIG_THING_SMOKE : z == 0x002A ? FIG_THING_LEAK : FIG_THING_DOOR;
}

// ----- what it says -----

static float cell_pct(int mv)            // a 3 V cell's charge, roughly: they stay near 3 V and then fall
{
    const float v = mv / 1000.0f;
    const float p = v >= 3.0f ? 100 : v >= 2.8f ? 60 + (v - 2.8f) * 200 : v >= 2.6f ? 20 + (v - 2.6f) * 200 : (v - 2.1f) * 40;
    return p < 0 ? 0 : p > 100 ? 100 : p;
}
/// A value of slot s's: into its thing, and told only when it changed something.
static void put(device_t *d, int s, uint16_t what, float v)
{
    const int o = owner(d, s);
    fig_thing_t was, t;
    thing_of(d, o, &t);
    was = t;
    t.has |= what; t.reachable = true;
    switch (what) {
    case FIG_THING_ON: t.on = v > 0.5f; break;
    case FIG_THING_LEVEL: t.level = v; break;
    case FIG_THING_WARMTH: t.warmth = v; break;
    case FIG_THING_POSITION: t.position = v; break;
    case FIG_THING_TARGET: t.target = v; break;
    case FIG_THING_TEMPERATURE: t.temperature = v; break;
    case FIG_THING_HUMIDITY: t.humidity = v; break;
    case FIG_THING_ACTIVE: t.active = v > 0.5f; d->still = 0; break;
    case FIG_THING_POWER: t.power = v; break;
    case FIG_THING_BATTERY: t.battery = v; break;
    case FIG_THING_ENERGY: t.energy = v; break;
    }
    if (d->back > 0 && d->backWhat == what && d->backSlot == o) d->back = 0;
    if (memcmp(&was, &t, sizeof t)) fig_thing_report(&ZIGBEE, &t);
}
/// … said the standard way: not when its driver has it from elsewhere, and corrected when the driver says how.
static void got(device_t *d, int s, uint16_t what, float v)
{
    if (d->drv) {
        const drv_rule_t *r = rule_for(d, DRV_STD, what);
        if ((d->drv->given | d->drv->off) & what) return;
        if (r) v = turned(what, r->invert, v * r->scale);
    }
    put(d, s, what, v);
    // a motion sensor that never says "over" (Aqara's) is over after a while without another
    if (what == FIG_THING_ACTIVE && v > 0.5f && kind_of(d, s) == FIG_THING_MOTION) d->still = fig_now() + (strncmp(d->k.model, "lumi.", 5) ? 600 : 90);
}
/// … as its driver finds it: a data point's or an attribute's number.
static void got_by(device_t *d, const drv_rule_t *r, float raw)
{
    const float v = turned(r->what, r->invert, raw * r->scale / percent(r->what));
    if (r->what == FIG_THING_ON) d->lit = v > 0.5f;
    put(d, 0, r->what, v);
}
static int slot_with(const device_t *d, uint8_t ep, uint16_t fn)
{
    for (int s = 0; s < d->k.n; s++) if (d->k.s[s].ep == ep && d->k.s[s].fn & fn) return s;
    return -1;
}

typedef struct { uint8_t type; bool number; int64_t v; const uint8_t *s; int n; } attr_t;
/// The value of `type` at *p, stepped over: false when it doesn't fit before e, or isn't one the library has.
static bool take(const uint8_t **p, const uint8_t *e, uint8_t type, attr_t *a, int depth)
{
    int n;
    *a = (attr_t){ .type = type };
    if (type == 0) return true;
    if (type >= 0x08 && type <= 0x0F) n = type - 0x07;
    else if (type >= 0x18 && type <= 0x1F) n = type - 0x17;
    else if (type >= 0x20 && type <= 0x27) n = type - 0x1F;
    else if (type >= 0x28 && type <= 0x2F) n = type - 0x27;
    else if (type == 0x10 || type == 0x30) n = 1;
    else if (type == 0x31 || type == 0x38 || type == 0xE8 || type == 0xE9) n = 2;
    else if (type == 0x39 || type == 0xE0 || type == 0xE1 || type == 0xE2 || type == 0xEA) n = 4;
    else if (type == 0x3A || type == 0xF0) n = 8;
    else if (type == 0xF1) n = 16;
    else if (type == 0x41 || type == 0x42) {
        if (e - *p < 1) return false;
        n = *(*p)++;
        if (n == 0xFF) n = 0;
        if (e - *p < n) return false;
        a->s = *p; a->n = n; *p += n;
        return true;
    } else if (type == 0x43 || type == 0x44) {
        if (e - *p < 2) return false;
        n = (*p)[0] | (*p)[1] << 8; *p += 2;
        if (n == 0xFFFF) n = 0;
        if (e - *p < n) return false;
        a->s = *p; a->n = n; *p += n;
        return true;
    } else if ((type == 0x48 || type == 0x4C || type == 0x50 || type == 0x51) && depth < 3) {   // an array, a structure
        const bool each = type == 0x4C;
        uint8_t et = 0;
        if (!each) { if (e - *p < 1) return false; et = *(*p)++; }
        if (e - *p < 2) return false;
        int count = (*p)[0] | (*p)[1] << 8; *p += 2;
        if (count == 0xFFFF) count = 0;
        while (count--) {
            attr_t in;
            if (each) { if (e - *p < 1) return false; et = *(*p)++; }
            if (!et || !take(p, e, et, &in, depth + 1)) return false;
        }
        return true;
    } else return false;
    if (e - *p < n) return false;
    if (n <= 8 && type != 0x38 && type != 0x39 && type != 0x3A) {
        uint64_t v = 0;
        for (int i = 0; i < n; i++) v |= (uint64_t)(*p)[i] << (8 * i);
        if (type >= 0x28 && type <= 0x2F && n < 8 && v >> (8 * n - 1) & 1) v |= ~0ull << (8 * n);
        a->v = (int64_t)v; a->number = true;
    }
    *p += n;
    return true;
}
static void words_of(const attr_t *a, char *out, int cap)
{
    int k = 0;
    for (int i = 0; i < a->n && k < cap - 1; i++) if (a->s[i] >= ' ' && a->s[i] < 127) out[k++] = (char)a->s[i];     // (some pad with zeros)
    while (k && out[k - 1] == ' ') k--;
    out[k] = 0;
}
/// Aqara's own record in its reports: tag, type, value … ; its battery's millivolts are under tag 1.
static void aqara(device_t *d, const attr_t *a)
{
    const uint8_t *p = a->s, *e = a->s + a->n;
    while (e - p >= 2) {
        const uint8_t tag = p[0], type = p[1];
        attr_t v;
        p += 2;
        if (!take(&p, e, type, &v, 0)) return;
        if (tag == 1 && v.number && v.v > 1500 && v.v < 4000 && d->k.n) got(d, 0, FIG_THING_BATTERY, cell_pct((int)v.v));
    }
}
static void zone_status(device_t *d, int s, uint16_t st)
{
    got(d, s, FIG_THING_ACTIVE, st & 3 ? 1 : 0);
    if (st & 8 && !(d->k.s[s].fn & FIG_THING_BATTERY)) got(d, s, FIG_THING_BATTERY, 5);          // ("battery low" is all some say)
}
/// The metering cluster's counter, and how it counts. Tuya's plugs count hundredths of a kWh, and don't say so (or say 1).
static void heard_counter(device_t *d, uint8_t ep, uint16_t id, int64_t v)
{
    const int s = slot_with(d, ep, FIG_THING_POWER | F_METER);
    if (s < 0) return;
    if (id == 0x0300) d->unit = (uint8_t)v;
    else if (id == 0x0301 && v > 0 && v <= 0xFFFFFF) d->emul = (uint32_t)v;
    else if (id == 0x0302 && v > 0 && v <= 0xFFFFFF) d->ediv = (uint32_t)v;
    else if (id == 0x0000 && d->scaled && !d->unit && v >= 0 && v < 0xFFFFFFFFFFFF) {
        const uint32_t div = d->ediv > 1 ? d->ediv : !strncmp(d->k.maker, "_TZ", 3) ? 100 : 1;
        const float kwh = (float)v * (d->emul ? d->emul : 1) / div;
        if (!(kwh < 1e7f)) return;
        if (!(d->meters >> s & 1)) { d->meters |= 1 << s; d->meterAt = fig_now() + METER_S; }
        got(d, s, FIG_THING_ENERGY, kwh);
    }
}
static void heard_attr(device_t *d, uint8_t ep, uint16_t cluster, uint16_t maker, uint16_t id, const attr_t *a)
{
    int s;
    const float v = (float)a->v;
    if (drv_watching()) {
        char w[40] = "";
        if (a->s) words_of(a, w, sizeof w);
        printf("@HEARD %04x endpoint %d attr 0x%04X 0x%04X", d->k.nwk, ep, cluster, id);
        if (maker) printf(" maker 0x%04X", maker);
        if (a->number) printf(" = %lld\n", (long long)a->v); else printf(" = \"%s\"\n", w);
    }
    for (int i = 0; d->drv && a->number && d->k.n && i < d->drv->n; i++) {
        const drv_rule_t *r = &d->drv->r[i];
        if (r->from == DRV_ATTR && r->cluster == cluster && r->attr == id && (!r->maker || r->maker == maker)) { got_by(d, r, v); return; }
    }
    if (cluster == C_BASIC) {
        if (id == 0x0004 && a->s) words_of(a, d->k.maker, sizeof d->k.maker);
        else if (id == 0x0005 && a->s) words_of(a, d->k.model, sizeof d->k.model);
        else if (id == 0x0007 && a->number) d->k.power = (uint8_t)(a->v & 0x7F);
        else if (id == 0xFF01 && a->s) aqara(d, a);
        return;
    }
    if (cluster == C_AQARA) { if (id == 0x00F7 && a->s) aqara(d, a); return; }
    if (!a->number) return;
    switch (cluster) {
    case C_ONOFF:
        if (id) return;
        s = slot_with(d, ep, FIG_THING_ON);
        if (s >= 0) got(d, s, FIG_THING_ON, v);
        else if (!strncmp(d->k.model, "lumi.sensor_mag", 15) && d->k.n) got(d, 0, FIG_THING_ACTIVE, v);       // (Aqara's first door sensors say it as a switch)
        break;
    case C_LEVEL: if (!id && (s = slot_with(d, ep, FIG_THING_LEVEL)) >= 0 && a->v <= 254) got(d, s, FIG_THING_LEVEL, v / 254); break;
    case C_COLOR:
        if ((s = slot_with(d, ep, FIG_THING_WARMTH)) < 0 || a->v <= 0 || a->v > 1000) return;
        if (id == 0x400B) d->k.s[s].cool = (uint16_t)a->v;
        else if (id == 0x400C) d->k.s[s].warm = (uint16_t)a->v;
        else if (id == 0x0007 && d->k.s[s].warm > d->k.s[s].cool) {
            const float w = (v - d->k.s[s].cool) / (d->k.s[s].warm - d->k.s[s].cool);
            got(d, s, FIG_THING_WARMTH, w < 0 ? 0 : w > 1 ? 1 : w);
        }
        break;
    case C_COVER: if (id == 0x0008 && (s = slot_with(d, ep, FIG_THING_POSITION)) >= 0 && a->v <= 100) got(d, s, FIG_THING_POSITION, 1 - v / 100); break;
    case C_THERMO:
        if ((s = slot_with(d, ep, FIG_THING_TARGET)) < 0 || a->v == -32768) return;
        if (id == 0x0000) got(d, s, FIG_THING_TEMPERATURE, v / 100);
        else if (id == 0x0012) got(d, s, FIG_THING_TARGET, v / 100);
        break;
    case C_TEMP: if (!id && a->v != -32768 && (s = slot_with(d, ep, FIG_THING_TEMPERATURE)) >= 0) got(d, s, FIG_THING_TEMPERATURE, v / 100); break;
    case C_HUMID: if (!id && a->v != 0xFFFF && (s = slot_with(d, ep, FIG_THING_HUMIDITY)) >= 0) got(d, s, FIG_THING_HUMIDITY, v / 100); break;
    case C_OCCUPIED: if (!id && (s = slot_with(d, ep, FIG_THING_ACTIVE)) >= 0) got(d, s, FIG_THING_ACTIVE, a->v & 1); break;
    case C_ELECTRIC: case C_METER: {
        const bool m = cluster == C_METER;
        if (m) heard_counter(d, ep, id, a->v);
        if ((s = slot_with(d, ep, m ? F_METER : FIG_THING_POWER)) < 0) return;
        slot_t *k = &d->k.s[s];
        if (id == (m ? 0x0301 : 0x0604)) { if (a->v > 0 && a->v <= 0xFFFF) k->mul = (uint16_t)a->v; }
        else if (id == (m ? 0x0302 : 0x0605)) { if (a->v > 0 && a->v <= 0xFFFF) k->div = (uint16_t)a->v; }
        else if (id == (m ? 0x0400 : 0x050B) && a->v != -32768) got(d, s, FIG_THING_POWER, v * k->mul / k->div * (m ? 1000 : 1));   // (metering counts in kW)
        break;
    }
    case C_POWER:
        if ((s = slot_with(d, ep, FIG_THING_BATTERY)) < 0) return;
        if (id == 0x0021 && a->v <= 200) got(d, s, FIG_THING_BATTERY, v / 2);
        else if (id == 0x0020 && a->v > 0 && a->v < 0xFF) {                   // (tenths of a volt, for those with no percent)
            fig_thing_t t;
            thing_of(d, owner(d, s), &t);
            if (!(t.has & FIG_THING_BATTERY)) got(d, s, FIG_THING_BATTERY, cell_pct((int)a->v * 100));
        }
        break;
    case C_IAS:
        if ((s = slot_with(d, ep, F_IAS)) < 0) return;
        if (id == 0x0001) { d->k.s[s].zone = (uint16_t)a->v; d->k.s[s].kind = (uint8_t)zone_kind((uint16_t)a->v); show(d); }
        else if (id == 0x0002) zone_status(d, s, (uint16_t)a->v);
        break;
    }
}
static void heard_ias(device_t *d, const zb_event_t *e, uint8_t seqno, uint8_t cmd, const uint8_t *p, int n)
{
    const int s = slot_with(d, e->ep, F_IAS);
    if (cmd == 0x01) {                                       // it asks to be enrolled: its zone type, then its maker
        const uint8_t b[2] = { 0, (uint8_t)((s < 0 ? 0 : s) + 1) };
        if (s >= 0 && n >= 2 && d->k.s[s].kind == FIG_THING_OTHER) { d->k.s[s].zone = p[0] | p[1] << 8; d->k.s[s].kind = (uint8_t)zone_kind(d->k.s[s].zone); }
        answer(d, e->ep, C_IAS, true, true, seqno, 0x00, b, 2);
    } else if (cmd == 0x00 && n >= 2 && s >= 0) zone_status(d, s, p[0] | p[1] << 8);
}
#define Y2000 946684800                  // 2000-01-01, in seconds since 1970
/// The time in seconds since 1970, and how far ahead of it the clock here is (summer time counted in). False: not set.
static bool clock_now(uint32_t *utc, int *off)
{
    const time_t now = time(NULL);
    if (now < 1700000000) return false;
    struct tm l, g;
    localtime_r(&now, &l); gmtime_r(&now, &g);
    *utc = (uint32_t)now;
    *off = (l.tm_hour - g.tm_hour) * 3600 + (l.tm_min - g.tm_min) * 60;
    if (l.tm_yday != g.tm_yday) *off += (l.tm_year != g.tm_year ? l.tm_year > g.tm_year : l.tm_yday > g.tm_yday) ? 86400 : -86400;
    return true;
}
/// The clock some thermostats keep by: seconds since 2000, in UTC and here.
static bool time_attr(uint16_t id, uint8_t **p)
{
    uint32_t t;
    int off;
    if (!clock_now(&t, &off)) return false;
    t -= Y2000;
    switch (id) {
    case 0x0000: *(*p)++ = 0; *(*p)++ = T_UTC; put32(p, t); return true;
    case 0x0001: *(*p)++ = 0; *(*p)++ = T_MAP8; *(*p)++ = 0x03; return true;           // master, synchronised
    case 0x0002: *(*p)++ = 0; *(*p)++ = T_S32; put32(p, (uint32_t)off); return true;   // (summer time counted in)
    case 0x0007: *(*p)++ = 0; *(*p)++ = T_U32; put32(p, t + (uint32_t)off); return true;
    }
    return false;
}
/// It reads something of the hub's.
static void asked_for(device_t *d, const zb_event_t *e, uint8_t seqno, bool toServer, const uint8_t *p, int n)
{
    uint8_t b[ZB_DATA_MAX - 3], *o = b;
    for (; n >= 2 && o - b < (int)sizeof b - 10; p += 2, n -= 2) {
        const uint16_t id = p[0] | p[1] << 8;
        put16(&o, id);
        if (e->cluster != C_TIME || !time_attr(id, &o)) *o++ = 0x86;     // no such attribute
    }
    answer(d, e->ep, e->cluster, false, toServer, seqno, G_READ_RSP, b, (int)(o - b));
}

// ----- Tuya's own protocol, in cluster 0xEF00: numbered data points (dp), each a type, a length and its bytes, the highest first -----

enum { TU_SET = 0x00, TU_RESPONSE = 0x01, TU_REPORT = 0x02, TU_STATUS = 0x05, TU_STATUS2 = 0x06, TU_TIME = 0x24, TU_ONLINE = 0x25 };
enum { TU_BOOL = 1, TU_VALUE = 2, TU_ENUM = 4, TU_BITS = 5 };
static uint8_t *big32(uint8_t *p, uint32_t v) { for (int i = 24; i >= 0; i -= 8) *p++ = (uint8_t)(v >> i); return p; }
static void heard_tuya(device_t *d, uint8_t ep, uint8_t cmd, const uint8_t *p, int n)
{
    uint8_t b[12], *o = b;
    uint32_t t;
    int off;
    if (n < 2) return;
    const uint8_t *const head = p, *const end = p + n;
    p += 2;                                                  // (its own count of messages, or a length it repeats)
    switch (cmd) {
    case TU_RESPONSE: case TU_REPORT: case TU_STATUS: case TU_STATUS2:
        while (end - p >= 4) {
            const uint8_t dp = p[0], type = p[1];
            const int len = p[2] << 8 | p[3];
            p += 4;
            if (end - p < len) return;
            const bool number = ((type == TU_BOOL || type == TU_ENUM) && len == 1) || (type == TU_VALUE && len == 4) || (type == TU_BITS && len >= 1 && len <= 4);
            uint32_t v = 0;
            for (int i = 0; number && i < len; i++) v = v << 8 | p[i];
            if (drv_watching()) {
                printf("@HEARD %04x dp %d %s", d->k.nwk, dp, type == TU_BOOL ? "bool" : type == TU_VALUE ? "value" : type == TU_ENUM ? "enum" : type == TU_BITS ? "bits" : type == 3 ? "text" : "raw");
                if (number) printf(" = %d\n", (int)(int32_t)v);
                else { printf(" ="); for (int i = 0; i < len && i < 24; i++) printf(" %02x", p[i]); printf("\n"); }
            }
            for (int i = 0; d->drv && number && d->k.n && i < d->drv->n; i++) {
                const drv_rule_t *r = &d->drv->r[i];
                if (r->from == DRV_DP && r->dp == dp) got_by(d, r, (float)(int32_t)v);
            }
            p += len;
        }
        break;
    case TU_TIME:                                            // "what time is it?": here and in UTC, for its display and its week's plan
        if (!clock_now(&t, &off)) return;
        if (d->drv && d->drv->since2000) t -= Y2000;
        put16(&o, 8);
        o = big32(big32(o, t), t + (uint32_t)off);
        send(d, ep, C_TUYA, true, TU_TIME, b, (int)(o - b));
        break;
    case TU_ONLINE: b[0] = head[0]; b[1] = head[1]; b[2] = 1; send(d, ep, C_TUYA, true, TU_ONLINE, b, 3); break;      // "is there a network?": yes
    }
}
/// A data point asked for.
static fig_err_t tuya_set(device_t *d, uint8_t dp, uint8_t type, int32_t v)
{
    seq++;
    uint8_t f[3 + 6 + 4] = { 0x11, seq, TU_SET, 0, seq, dp, type, 0, type == TU_VALUE ? 4 : 1 };
    if (type == TU_VALUE) big32(f + 9, (uint32_t)v); else f[9] = (uint8_t)v;
    return zbp_send(d->k.nwk, d->k.s[0].ep, C_TUYA, f, type == TU_VALUE ? 13 : 10);
}

static void heard(device_t *d, const zb_event_t *e)
{
    const uint8_t *p = e->data, *end = e->data + e->len;
    if (e->len < 3) return;
    const uint8_t fc = *p++;
    const bool own = (fc & 3) == 1, maker = fc & 4, fromServer = fc & 8, quiet = fc & 0x10;
    if (fc & 2 || (maker && end - p < 4)) return;
    const uint16_t code = maker ? p[0] | p[1] << 8 : 0;
    if (maker) p += 2;
    const uint8_t seqno = p[0], cmd = p[1];
    p += 2;
    d->lqi = e->lqi;
    uint8_t status = 0;
    if (!own) {
        switch (cmd) {
        case G_READ: if (!maker) asked_for(d, e, seqno, fromServer, p, (int)(end - p)); return;
        case G_READ_RSP: case G_REPORT:
            if (cmd == G_READ_RSP && e->cluster == C_METER && (d->at == AT_SETUP || d->at == AT_REFRESH) && d->i % NSTEPS == S_ENERGY) d->scaled = true;
            while (end - p >= 3) {
                const uint16_t id = p[0] | p[1] << 8;
                attr_t a;
                p += 2;
                if (cmd == G_READ_RSP) { if (*p++) continue; if (end - p < 1) break; }     // (a status: it doesn't have it)
                const uint8_t type = *p++;
                if (!take(&p, end, type, &a, 0)) break;
                heard_attr(d, e->ep, e->cluster, code, id, &a);
            }
            break;
        case G_DEFAULT_RSP: case G_WRITE_RSP: case G_REPORTING_RSP: break;
        default: status = 0x81;                               // a command the hub doesn't know
        }
        if (cmd == G_READ_RSP || cmd == G_WRITE_RSP || cmd == G_REPORTING_RSP || cmd == G_DEFAULT_RSP) {
            if (d->asked && d->at >= AT_BASIC && d->at < AT_READY && d->sentTo == e->cluster) answered(d);
            return;
        }
    } else if (e->cluster == C_IAS && fromServer) {
        heard_ias(d, e, seqno, cmd, p, (int)(end - p));
        if (cmd == 0x01) return;
    } else if (e->cluster == C_TUYA && fromServer) {
        heard_tuya(d, e->ep, cmd, p, (int)(end - p));
        if (d->asked && d->at >= AT_SETUP && d->at < AT_READY && d->sentTo == C_TUYA) answered(d);                // (some say it all without a word of thanks)
    } else if (e->cluster == C_CHECKIN && fromServer && cmd == 0x00) {        // "anything for me?": no
        answer(d, e->ep, C_CHECKIN, true, true, seqno, 0x00, (const uint8_t[]){ 0, 0, 0 }, 3);
        return;
    } else if (e->cluster == C_OTA && !fromServer && cmd == 0x01) {           // a newer firmware for it? none here
        answer(d, e->ep, C_OTA, true, false, seqno, 0x02, (const uint8_t[]){ 0x98 }, 1);
        return;
    }
    if (!quiet) answer(d, e->ep, e->cluster, false, fromServer, seqno, G_DEFAULT_RSP, (const uint8_t[]){ cmd, status }, 2);   // (some leave a hub that doesn't)
}

// ----- the network's news -----

static void state(zb_state_t s, fig_err_t e)
{
    if (net.state == s && net.error == e) return;
    net.state = s; net.error = e; ver++;
    if (s != ZB_ON) net.open_until = 0;
}
static void here(uint64_t ieee, uint16_t nwk, bool joined)
{
    device_t *d = by_ieee(ieee);
    device_t *other = by_nwk(nwk);
    if (other && other != d) other->k.nwk = 0xFFFE;          // (the address was given to another: the old one's no longer known)
    if (!d) {
        if (!(d = add(ieee, nwk))) { ESP_LOGW(TAG, "no room for another device"); return; }
        d->fresh = true;
        begin(d, joined ? 0.5 : 2.5);                         // (its keys may still be on their way)
        return;
    }
    const bool moved = d->k.nwk != nwk;
    d->k.nwk = nwk; d->heard = fig_now(); d->fails = 0;
    if (joined || d->failed || !d->k.n) {                     // paired again: whatever it was told before, it has forgotten
        if (joined) d->fresh = true;
        if (d->at == AT_READY || joined) { d->k.n = 0; begin(d, 0.5); }
        return;
    }
    if (moved) save(d);
    if (d->at == AT_READY && !sleepy(d)) next(d, AT_REFRESH, 1);     // powered up again: its values may have changed
}
static void sent(device_t *d, bool ok)
{
    if (ok) return;                                           // (its answer is what counts)
    if (d->at != AT_READY || sleepy(d)) return;
    if (++d->fails >= 2 && d->reach) { d->reach = false; show(d); d->due = fig_now() + 60; }
}
static void event(const zb_event_t *e)
{
    device_t *d;
    switch (e->type) {
    case ZBE_UP:
        net.channel = e->channel; net.pan = e->pan;
        state(ZB_ON, FIG_OK);
        fig_settings_set(&HUB_APP, "zb", "1");
        ESP_LOGI(TAG, "the network is up on channel %d, %d devices", e->channel, nd);
        for (int i = 0, k = 0; i < nd; i++) if (D[i]->k.n) next(D[i], AT_REFRESH, 1 + 0.4 * k++);     // read, one after another (one asleep: again when it speaks)
        if (openFor) { zbp_permit(openFor); openFor = 0; }
        break;
    case ZBE_FAILED:
        openFor = 0;
        if ((int8_t)e->status == FIG_ERR_NOT_FOUND) { fig_settings_set(&HUB_APP, "zb", ""); state(ZB_OFF, FIG_OK); }
        else state(ZB_FAILED, (int8_t)e->status);
        break;
    case ZBE_PERMIT: net.open_until = e->status ? fig_now() + e->status : 0; ver++; break;
    case ZBE_JOINED: here(e->ieee, e->nwk, true); break;
    case ZBE_HERE: here(e->ieee, e->nwk, false); break;
    case ZBE_LEFT:
        if (!(d = by_ieee(e->ieee))) break;
        if (!d->k.n) { drop(d); break; }                       // (never got to know it)
        d->reach = false; next(d, AT_READY, 0); d->due = 0; show(d);
        break;
    case ZBE_ENDPOINTS:
        if (!(d = by_nwk(e->nwk)) || d->at != AT_ENDPOINTS || !d->asked || e->status) break;
        d->n = 0; d->k.n = 0;
        for (int i = 0; i < e->len && d->n < sizeof d->eps; i++) if (e->data[i] >= 1 && e->data[i] <= 240) d->eps[d->n++] = e->data[i];
        d->heard = fig_now();
        answered(d);
        break;
    case ZBE_CLUSTERS:
        if (!(d = by_nwk(e->nwk)) || d->at != AT_CLUSTERS || !d->asked || d->i >= d->n) break;
        if (!e->status && e->ep != d->eps[d->i]) break;        // (an earlier one's, late)
        if (!e->status) slot_from(d, e->ep, e->device, e->data, e->len);
        answered(d);
        break;
    case ZBE_BOUND:
        if (!(d = by_nwk(e->nwk)) || d->at != AT_SETUP || !d->asked) break;
        if (binds(d->i % NSTEPS)) answered(d);
        break;
    case ZBE_DATA:
        d = e->ieee ? by_ieee(e->ieee) : by_nwk(e->nwk);
        if (!d) { if (e->ieee) here(e->ieee, e->nwk, false); break; }          // (in the network and not known: asked who it is)
        if (d->k.nwk != e->nwk) { d->k.nwk = e->nwk; if (d->k.n) save(d); }
        d->heard = fig_now(); d->fails = 0;
        if (!d->reach && d->at == AT_READY && d->k.n) { d->reach = true; show(d); if (!sleepy(d)) next(d, AT_REFRESH, 0.5); }
        if (d->failed && d->at == AT_READY) begin(d, 0.2);
        if (d->stale && d->at == AT_READY && d->k.n) { d->stale = false; next(d, first(d), 0.1); }      // (awake now, and for a moment)
        heard(d, e);
        break;
    case ZBE_SENT: if ((d = by_nwk(e->nwk))) sent(d, !e->status); break;
    }
}

// ----- as time goes by -----

#define QUIET_MAINS 900                  // s without a word from one with power: asked something
#define QUIET_CELL (25 * 3600)           // … from one on a battery: gone
#define ROUNDS 20                        // after a restart, one on a battery is asked for its values this often, ROUND s apart: a
#define ROUND 30                         //   question waits some 7 s for it to wake. Then it's left to speak when it has something
static double tick(device_t *d, double t)   // when it next wants one
{
    double when = 1e30;
    if (d->still > 0) {
        if (t >= d->still) { d->still = 0; for (int s = 0; s < d->k.n; s++) if (d->k.s[s].fn & (FIG_THING_ACTIVE | F_IAS)) { put(d, s, FIG_THING_ACTIVE, 0); break; } }
        else when = fmin(when, d->still);
    }
    if (net.state != ZB_ON) return when;
    if (d->at != AT_READY) {
        if (t >= d->due) { if (d->asked) unanswered(d); else ask(d); }
        return fmin(when, d->at == AT_READY ? when : d->due);
    }
    if (!d->k.n) return when;
    if (d->back > 0) {                                        // what came of the last change
        if (t >= d->back) {
            d->back = 0;
            const slot_t *k = &d->k.s[d->backSlot];
            for (int v = 0; v < NVALUES; v++)
                if (VALUES[v].fn == d->backWhat && VALUES[v].fn & k->fn && !(VALUES[v].cluster == C_THERMO && !VALUES[v].attr)) { read_attrs(d, k->ep, VALUES[v].cluster, &VALUES[v].attr, 1); break; }
        } else when = fmin(when, d->back);
    }
    if (sleepy(d)) {
        const double gone = d->heard + QUIET_CELL;
        if (d->stale && d->reach && d->rounds < ROUNDS) {
            if (t >= d->again) { d->rounds++; d->again = t + ROUND; next(d, first(d), 0); return fmin(when, t); }
            when = fmin(when, d->again);
        }
        if (d->reach && t >= gone) { d->reach = false; show(d); }
        return d->reach ? fmin(when, gone) : when;
    }
    if (d->meters && d->reach) {                              // (few of them report it, and the hub needn't know it sooner)
        if (t >= d->meterAt) {
            const uint16_t a = 0;
            d->meterAt = t + METER_S;
            for (int s = 0; s < d->k.n; s++) if (d->meters >> s & 1) read_attrs(d, d->k.s[s].ep, C_METER, &a, 1);
        }
        when = fmin(when, d->meterAt);
    }
    const double ping = fmax(d->due, d->reach ? d->heard + QUIET_MAINS : 0);       // (one out of reach: every five minutes, and as its page opens)
    if (t >= ping) {                                          // "are you there?": the version of its library
        const uint16_t a = 0;
        d->due = t + (d->reach ? 20 : 300);
        read_attrs(d, d->k.s[0].ep, C_BASIC, &a, 1);
        return fmin(when, d->due);
    }
    return fmin(when, ping);
}
static volatile int conOpen = -1;
static volatile bool conSay;
static void say(void);
double zb_frame(void)
{
    static zb_event_t e;
    const double t = fig_now();
    if (net.state == ZB_NONE) return 1e30;
    if (conOpen >= 0) { const int s = conOpen; conOpen = -1; const fig_err_t r = zb_open(s); printf(r ? "@ERR zb: %s\n" : "@OK zb open\n", fig_err_str(r)); }
    if (conSay) { conSay = false; say(); }
    drv_frame();
    if (net.state == ZB_LISTENING && !fig_radio_last()->running) {
        const int ch = fig_radio_best();
        const fig_err_t r = zbp_start(ch ? ch : 15);
        state(r ? ZB_FAILED : ZB_STARTING, r);
    }
    for (int i = 0; i < 12 && zbp_next(&e); i++) event(&e);
    if (net.open_until > 0 && t >= net.open_until) { net.open_until = 0; ver++; }
    double when = net.open_until > 0 ? net.open_until : 1e30;
    for (int i = 0; i < nd; i++) when = fmin(when, tick(D[i], t));
    return when;
}

// ----- the driver -----

/// A value set the way its driver says. FIG_ERR_UNSUPPORTED: it says nothing of it, the standard's is the way.
static fig_err_t set_by(device_t *d, uint16_t what, float v)
{
    const drv_rule_t *r = rule_for(d, DRV_DP, what), *on = rule_for(d, DRV_DP, FIG_THING_ON);
    if (!r) return FIG_ERR_UNSUPPORTED;
    if (what == FIG_THING_LEVEL && on) {                      // (its brightness and its switch are two things to it)
        if (v < 0.005f) return set_by(d, FIG_THING_ON, 0);
        if (!d->lit) set_by(d, FIG_THING_ON, 1);
    }
    if (what == FIG_THING_ON) d->lit = v > 0.5f;
    if (what == FIG_THING_TARGET) v = v < -50 ? -50 : v > 100 ? 100 : v;
    const float raw = turned(what, r->invert, v) * percent(what) / r->scale;
    const int32_t n = (int32_t)lroundf(raw < -2e9f ? -2e9f : raw > 2e9f ? 2e9f : raw);
    if (r->from == DRV_DP) return tuya_set(d, r->dp, r->type, n);
    uint8_t b[8];
    return send_maker(d, d->k.s[0].ep, r->cluster, r->maker, G_WRITE, b, typed(b, r->attr, r->type, n));
}
static fig_err_t zb_set(const char *id, int what, float v)
{
    int s = 0;
    device_t *d = of_id(id, &s);
    if (!d) return FIG_ERR_NOT_FOUND;
    if (net.state != ZB_ON) return FIG_ERR_OFFLINE;
    const slot_t *k = &d->k.s[s];
    uint8_t b[8], *p = b;
    fig_err_t e = FIG_ERR_UNSUPPORTED;
    v = isfinite(v) ? v : 0;
    if (d->drv && s == owner(d, 0) && (e = set_by(d, (uint16_t)what, v)) != FIG_ERR_UNSUPPORTED) return e;         // (it says what came of it by itself)
    const drv_rule_t *r = rule_for(d, DRV_STD, (uint16_t)what);
    if (r) v = turned((uint16_t)what, r->invert, v) / r->scale;
    const float u = v < 0 ? 0 : v > 1 ? 1 : v;
    switch (what) {
    case FIG_THING_ON: e = send(d, k->ep, C_ONOFF, true, v > 0.5f, NULL, 0); break;
    case FIG_THING_LEVEL: {
        const int l = (int)lroundf(u * 254);
        if (!l) { what = FIG_THING_ON; e = send(d, k->ep, C_ONOFF, true, 0, NULL, 0); break; }
        *p++ = (uint8_t)l; put16(&p, 5);                      // … in half a second, and on
        e = send(d, k->ep, C_LEVEL, true, 0x04, b, 3);
        break;
    }
    case FIG_THING_WARMTH:
        put16(&p, (uint16_t)lroundf(k->cool + u * (k->warm - k->cool))); put16(&p, 5);
        e = send(d, k->ep, C_COLOR, true, 0x0A, b, 4);
        break;
    case FIG_THING_POSITION:
        if (u > 0.995f) e = send(d, k->ep, C_COVER, true, 0x00, NULL, 0);
        else if (u < 0.005f) e = send(d, k->ep, C_COVER, true, 0x01, NULL, 0);
        else { b[0] = (uint8_t)lroundf((1 - u) * 100); e = send(d, k->ep, C_COVER, true, 0x05, b, 1); }
        break;
    case FIG_THING_TARGET:
        put16(&p, 0x0012); *p++ = T_S16; put16(&p, (uint16_t)(int16_t)lroundf(v * 100));
        e = send(d, k->ep, C_THERMO, false, G_WRITE, b, 5);
        break;
    }
    if (e == FIG_OK) { d->back = fig_now() + (what == FIG_THING_POSITION ? 20 : 2); d->backSlot = (uint8_t)s; d->backWhat = (uint16_t)what; }
    return e;
}
static fig_err_t zb_forget(const char *id)
{
    int s = 0;
    device_t *d = of_id(id, &s);
    if (!d) return FIG_ERR_NOT_FOUND;
    char k[24];
    if (net.state == ZB_ON) zbp_leave(d->k.ieee, d->k.nwk);
    key_of(d->k.ieee, k);
    fig_store_delete(&HUB_APP, k);
    for (int i = 0; i < d->k.n; i++) if (owner(d, i) == i) { id_of(d, i, k); hist_forget(k); fig_thing_gone(k); }
    drop(d);
    return FIG_OK;
}
static bool zb_about(const char *id, fig_thing_about_t *out)
{
    int s = 0;
    const device_t *d = of_id(id, &s);
    if (!d) return false;
    snprintf(out->maker, sizeof out->maker, "%s", d->k.maker);
    snprintf(out->model, sizeof out->model, "%s", d->k.model);
    out->signal = d->lqi ? d->lqi : -1;
    out->battery = d->k.power == 3;
    snprintf(out->file, sizeof out->file, "%s", d->drv ? d->drv->name : "");
    return true;
}
static fig_err_t zb_join(int seconds) { return zb_open(seconds); }
static const fig_things_driver_t ZIGBEE = { .id = "zb", .name = "Zigbee", .set = zb_set, .join = zb_join, .forget = zb_forget, .about = zb_about };

// ----- the network, asked for -----

fig_err_t zb_open(int seconds)
{
    switch (net.state) {
    case ZB_NONE: return FIG_ERR_UNSUPPORTED;
    case ZB_ON:
        if (!seconds) net.open_until = 0;
        ver++;
        return zbp_permit(seconds);
    case ZB_OFF: case ZB_FAILED: {
        if (!seconds) return FIG_OK;
        openFor = seconds;
        if (zbp_running()) {                                   // (the stack is up and had no network: the radio is its own, no search)
            const fig_err_t r = zbp_start(fig_radio_best() ? fig_radio_best() : 15);
            state(r ? ZB_FAILED : ZB_STARTING, r);
            return r;
        }
        const fig_err_t e = fig_radio_scan();                  // the first pairing: the quietest channel, then a network on it
        if (e) { state(ZB_FAILED, e); return e; }
        state(ZB_LISTENING, FIG_OK);
        return FIG_OK;
    }
    default: openFor = seconds; return FIG_OK;                 // (on its way)
    }
}
void zb_reset(void)
{
    while (nd) {
        device_t *d = D[nd - 1];
        char k[24];
        if (net.state == ZB_ON) zbp_leave(d->k.ieee, d->k.nwk);
        key_of(d->k.ieee, k);
        fig_store_delete(&HUB_APP, k);
        for (int i = 0; i < d->k.n; i++) if (owner(d, i) == i) { id_of(d, i, k); hist_forget(k); fig_thing_gone(k); }
        drop(d);
    }
    fig_settings_set(&HUB_APP, "zb", "");
    net = (zb_net_t){ .state = net.state == ZB_NONE ? ZB_NONE : ZB_OFF };
    ver++;
    if (net.state != ZB_NONE) zbp_reset();
}

void zb_look(const char *id)
{
    int s = 0;
    device_t *d = of_id(id, &s);
    if (d && !d->reach && d->at == AT_READY && d->k.n) d->due = 0;             // (asked with the next frame: tick)
    if (d && d->meters) d->meterAt = 0;
}

int zb_driven(const drv_t *v) { int n = 0; for (int i = 0; i < nd; i++) n += D[i]->drv == v; return n; }
void zb_drivers_changed(void)
{
    for (int i = 0; i < nd; i++) {
        device_t *d = D[i];
        const drv_t *v = drv_for(d->k.maker, d->k.model);
        if (v == d->drv) continue;
        if (!d->k.n || d->at < AT_SETUP) { d->drv = v; continue; }     // (still telling who it is: it's looked for again then)
        // its things as they were go, with what they had said; those it has now come, with the names the user gave them
        for (int s = 0; s < d->k.n; s++) {
            if (owner(d, s) != s) continue;
            char id[24];
            id_of(d, s, id);
            const fig_thing_t *t = fig_thing(id);
            if (!t) continue;
            const char *k = fig_thing_kind_name(t->kind);
            const size_t n = strlen(k);
            if (!strncmp(t->name, k, n) && (!t->name[n] || (t->name[n] == ' ' && strspn(t->name + n + 1, "0123456789") == strlen(t->name + n + 1)))) fig_thing_name(id, "", NULL);   // ("Device 2": what it was called for want of a name)
            fig_thing_gone(id);
        }
        d->drv = v; d->back = d->still = 0;
        show(d); name_it(d);
        bool more = false;                                     // it has something to be told, not only its values to be read
        for (int k = 0; v && k < v->n; k++) more |= v->r[k].from != DRV_STD;
        d->untold = more ? 3 : 0;
        d->stale = true; d->rounds = 0; d->again = 0;          // (one asleep: when it speaks, or it happens to hear)
        if (net.state == ZB_ON && !sleepy(d)) { d->stale = false; next(d, first(d), 0.2); }
        else if (d->at != AT_READY) { next(d, AT_READY, 0); d->due = 0; }
    }
    ver++;
}

// ----- the pairing page's list -----

int zb_new_count(void) { int n = 0; for (int i = 0; i < nd; i++) n += D[i]->fresh; return n; }
bool zb_new_at(int i, zb_new_t *o)
{
    for (int k = nd - 1; k >= 0; k--) {
        const device_t *d = D[k];
        if (!d->fresh || i--) continue;
        *o = (zb_new_t){ .maker = d->k.maker, .model = d->k.model, .ready = d->at == AT_READY && !d->failed, .failed = d->failed };
        if (d->k.n) id_of(d, owner(d, 0), o->id);
        const int all = d->k.n * NSTEPS;
        o->pct = d->at < AT_BASIC ? 10 : d->at == AT_BASIC ? 20 : d->at == AT_SETUP && all ? 25 + 75 * d->i / all : 100;
        return true;
    }
    return false;
}
void zb_new_clear(void) { for (int i = 0; i < nd; i++) D[i]->fresh = false; ver++; }

// ----- the start -----

static void load(const char *key, int len, void *ctx)
{
    (void)ctx;
    kept_t k;
    uint64_t ieee;
    int n = 0;
    if (len != sizeof k || !unhex16(key + 3, &ieee) || fig_store_get(&HUB_APP, key, &k, sizeof k, &n) != FIG_OK || n != sizeof k) return;
    if (k.ver != KEPT || k.ieee != ieee || k.n > SLOTS) return;
    device_t *d = add(k.ieee, k.nwk);
    if (!d) return;
    k.maker[sizeof k.maker - 1] = k.model[sizeof k.model - 1] = 0;
    for (int s = 0; s < k.n; s++) { if (!k.s[s].div) k.s[s].div = 1; if (k.s[s].kind > FIG_THING_OTHER) k.s[s].kind = FIG_THING_OTHER; }
    d->k = k;
    d->drv = drv_for(k.maker, k.model);
    d->at = AT_READY; d->reach = d->stale = true; d->heard = fig_now();
    show(d);
}
static void say(void)                    // (the console's `zb`, printed on the frame loop: the devices are its own)
{
    static const char *const S[] = { "none", "off", "listening", "starting", "on", "failed" };
    static const char *const A[] = { "new", "endpoints", "clusters", "who", "setting up", "reading", "ready" };
    for (int i = 0; i < nd; i++) {
        const device_t *d = D[i];
        char k[17];
        hex16(d->k.ieee, k);
        printf("@ZB %s %04x %s \"%s\" \"%s\" power %d, signal %d, %s%s\n", k, d->k.nwk, A[d->at], d->k.maker, d->k.model, d->k.power, d->lqi,
               d->reach ? "answers" : "silent", d->failed ? ", failed" : "");
        if (d->drv) printf("@ZB   driver %s\n", d->drv->name);
        for (int s = 0; s < d->k.n; s++) printf("@ZB   endpoint %d kind %d fn %04x zone %04x power %d/%d white %d-%d\n", d->k.s[s].ep, d->k.s[s].kind, d->k.s[s].fn, d->k.s[s].zone,
                                                d->k.s[s].mul, d->k.s[s].div, d->k.s[s].cool, d->k.s[s].warm);
    }
    printf("@OK zb %s, channel %d, PAN %04x, %d devices%s\n", S[net.state], net.channel, net.pan, nd, net.open_until > 0 ? ", open" : "");
}
/// zb · zb open [S] · zb close
static void cmd_zb(const char *a, const char *b)
{
    if (a && !strncmp(a, "open", 4)) { if (!b && a[4] == ' ') b = a + 5; conOpen = b ? atoi(b) : 180; }      // (the simulator hands the words as one)
    else if (a && !strcmp(a, "close")) conOpen = 0;
    else conSay = true;
}
#ifdef HOST
/// The simulator's power cut (tools/host/src/zb_fake.c): everything in memory gone, then the start from what flash has.
void zb_init(void);
void zb__restart(void)
{
    while (nd) { char k[24]; device_t *d = D[nd - 1]; for (int i = 0; i < d->k.n; i++) if (owner(d, i) == i) { id_of(d, i, k); fig_thing_gone(k); } drop(d); }
    net = (zb_net_t){ 0 };
    openFor = 0;
    extern void drv__forget(void);
    drv__forget();
    extern void hist__forget(void);
    hist__forget();
    extern void link__forget(void), link_init(void);
    link__forget();
    zb_init();
    hist_init();
    link_init();
}
#endif
void zb_init(void)
{
    char v[4];
    _Static_assert(DEVS <= 255 && SLOTS * NSTEPS <= 255, "the steps are counted in a byte");
    net.state = zbp_supported() ? ZB_OFF : ZB_NONE;
    if (net.state == ZB_NONE) return;
    fig_things_driver(&ZIGBEE);
    drv_init();
    fig_store_keys(&HUB_APP, "zb/", load, NULL);
    fig_console_add("zb", cmd_zb);
    if (fig_settings_get(&HUB_APP, "zb", v, sizeof v) && v[0] == '1') {
        const fig_err_t e = zbp_start(0);
        state(e ? ZB_FAILED : ZB_STARTING, e);
    }
}
