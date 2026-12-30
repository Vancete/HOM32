// The Zigbee stack in the simulator (hub/zb_port.h): a coordinator with no radio, and made-up devices that answer it with the
// frames real ones send, byte for byte, so hub/zigbee.c is the board's. A scenario (and `bin/hom32 dev`) plays them:
//   zb add KIND [NAME]               a device in pairing mode: it joins as soon as the network is open
//   zb say NAME WHAT VALUE           it reports: on level mireds pos target temp humidity motion alarm power battery
//                                    energy (its counter as it is: Wh for `plug`, hundredths of a kWh for `nous`), which isn't reported: it's read
//   zb mute NAME | zb unmute NAME    it stops answering (switched off at the wall, out of reach) | it's back, and says so
//   zb leave NAME                    it leaves on its own (reset by its button)
//   zb press NAME                    its own button: on or off, and it reports that
//   zb again NAME                    its button held: it forgets its network and wants to join
//   zb place NAME ROOM|CALLED        in a room and with a name of the user's, both once it has joined (either may be empty)
//   expect device NAME WHAT VALUE    the run fails unless the device is so: what it was told arrived as it should
//   zb quick on|off                  no time between question and answer (a whole home paired in a moment)
//   zb fail                          the stack's next start fails
//   zb fuzz N [SEED]                 N pieces of news made of chance: frames that lie about their length, types, clusters
//   zb restart                       the hub's side starts again, as after a power cut: from what it kept on flash
// Kinds: bulb white color plug strip blinds trv climate door motion aqara leak smoke odd snzb02 snzb04 nous
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "board.h"
#include "fig_things.h"
#include "host.h"
#include "radio.h"
#include "zb_port.h"

extern double host_now(void);

// ----- the devices -----

typedef struct { uint8_t ep; uint16_t cluster, id; uint8_t type; int64_t v; const char *s; } fattr_t;
typedef struct { uint8_t ep; uint16_t device; uint16_t in[10]; } fend_t;            // (its clusters, 0xFFFF ends them)
#define E 0xFFFF
typedef struct { const char *kind, *maker, *model; uint8_t power; fend_t ep[3]; fattr_t a[14]; } kind_t;
#define ON(e, v) { e, 6, 0, 0x10, v }
static const kind_t KINDS[] = {
    { "bulb", "IKEA of Sweden", "TRADFRI bulb E27 W 806lm", 1, { { 1, 0x0100, { 0, 3, 4, 5, 6, 8, E } } }, { ON(1, 0), { 1, 8, 0, 0x20, 254 } } },
    { "white", "Signify Netherlands B.V.", "LTA001", 1, { { 11, 0x010C, { 0, 3, 4, 5, 6, 8, 0x300, E } } },
      { ON(11, 1), { 11, 8, 0, 0x20, 152 }, { 11, 0x300, 7, 0x21, 366 }, { 11, 0x300, 0x400B, 0x21, 153 }, { 11, 0x300, 0x400C, 0x21, 454 } } },
    { "color", "_TZ3210_mja6r5ix", "TS0505B", 1, { { 1, 0x010D, { 0, 3, 4, 5, 6, 8, 0x300, E } } },
      { ON(1, 1), { 1, 8, 0, 0x20, 254 }, { 1, 0x300, 7, 0x21, 250 }, { 1, 0x300, 0x400B, 0x21, 153 }, { 1, 0x300, 0x400C, 0x21, 500 } } },
    { "plug", "_TZ3000_g5xawfcq", "TS011F", 1, { { 1, 0x0051, { 0, 3, 4, 5, 6, 0x702, 0xB04, E } } },
      { ON(1, 1), { 1, 0xB04, 0x50B, 0x29, 42 }, { 1, 0xB04, 0x604, 0x21, 1 }, { 1, 0xB04, 0x605, 0x21, 1 },
        { 1, 0x702, 0, 0x25, 12345 }, { 1, 0x702, 0x300, 0x30, 0 }, { 1, 0x702, 0x301, 0x22, 1 }, { 1, 0x702, 0x302, 0x22, 1000 } } },
    { "strip", "_TZ3000_18ejxno0", "TS0012", 1, { { 1, 0x0100, { 0, 4, 5, 6, E } }, { 2, 0x0100, { 4, 5, 6, E } } }, { ON(1, 0), ON(2, 1) } },
    { "blinds", "IKEA of Sweden", "FYRTUR block-out roller blind", 3, { { 1, 0x0202, { 0, 1, 3, 4, 5, 0x20, 0x102, E } } },
      { { 1, 0x102, 8, 0x20, 60 }, { 1, 1, 0x21, 0x20, 174 } } },
    { "trv", "Danfoss", "eTRV0100", 3, { { 1, 0x0301, { 0, 1, 3, 0x20, 0x201, 0x204, E } } },
      { { 1, 0x201, 0, 0x29, 1950 }, { 1, 0x201, 0x12, 0x29, 2100 }, { 1, 1, 0x21, 0x20, 160 } } },
    { "climate", "eWeLink", "TH01", 3, { { 1, 0x0302, { 0, 1, 3, 0x402, 0x405, E } } },
      { { 1, 0x402, 0, 0x29, 2134 }, { 1, 0x405, 0, 0x21, 4820 }, { 1, 1, 0x20, 0x20, 30 }, { 1, 1, 0x21, 0x20, 200 } } },
    { "door", "eWeLink", "DS01", 3, { { 1, 0x0402, { 0, 1, 3, 0x500, E } } }, { { 1, 0x500, 1, 0x31, 0x0015 }, { 1, 0x500, 2, 0x19, 0 }, { 1, 1, 0x21, 0x20, 144 } } },
    { "motion", "Philips", "SML001", 3, { { 2, 0x0107, { 0, 1, 3, 0x406, 0x400, 0x402, E } } },
      { { 2, 0x406, 0, 0x18, 0 }, { 2, 0x402, 0, 0x29, 1987 }, { 2, 1, 0x21, 0x20, 130 } } },
    { "aqara", "LUMI", "lumi.sensor_motion.aq2", 3, { { 1, 0x0107, { 0, 0x406, E } } }, { { 1, 0x406, 0, 0x18, 0 } } },
    { "leak", "HEIMAN", "WaterSensor-N", 3, { { 1, 0x0402, { 0, 1, 3, 0x500, E } } }, { { 1, 0x500, 1, 0x31, 0x002A }, { 1, 0x500, 2, 0x19, 0 }, { 1, 1, 0x21, 0x20, 200 } } },
    { "smoke", "HEIMAN", "SmokeSensor-N-3.0", 3, { { 1, 0x0402, { 0, 1, 3, 0x500, E } } }, { { 1, 0x500, 1, 0x31, 0x0028 }, { 1, 0x500, 2, 0x19, 0 }, { 1, 1, 0x21, 0x20, 190 } } },
    // real ones, as they describe themselves (endpoints, device types, clusters): read from a home's own on 2026-12-25
    { "snzb02", "SONOFF", "SNZB-02DR2", 3, { { 1, 0x0302, { 0, 1, 3, 0x402, 0x405, 0x20, 0xFC57, 0xFC11, E } } },
      { { 1, 0x402, 0, 0x29, 2010 }, { 1, 0x405, 0, 0x21, 5600 }, { 1, 1, 0x21, 0x20, 152 } } },
    { "snzb04", "SONOFF", "SNZB-04PR2", 3, { { 1, 0x0402, { 0, 1, 3, 0x20, 0x500, 0xFC57, 0xFC11, E } } },
      { { 1, 0x500, 1, 0x31, 0x0015 }, { 1, 0x500, 2, 0x19, 0 }, { 1, 1, 0x21, 0x20, 198 } } },
    // (its counter of energy is in hundredths of a kWh, and asked for its scale it says that it hasn't one: read on 2026-12-30)
    { "nous", "_TZ3008_reatplte", "TS011F", 1, { { 1, 0x010A, { 0, 3, 4, 5, 6, 0x702, 0xB04, 0xE001, 0xE000, E } }, { 242, 0x0061, { E } } },
      { ON(1, 1), { 1, 0xB04, 0x50B, 0x29, 0 }, { 1, 0xB04, 0x604, 0x21, 1 }, { 1, 0xB04, 0x605, 0x21, 10 }, { 1, 0x702, 0, 0x25, 56411 }, { 1, 0x702, 0x300, 0x30, 0 } } },
    { "odd", "_TZE200_9yapgbuv", "TS0601", 3, { { 1, 0x0051, { 0, 4, 5, 0xEF00, E } } }, { { 0 } } },
    // made up, for the drivers (tools/host/scenarios-480/card/drivers): a plug that says tenths of a watt; Tuya's own protocol, whose
    // data points are here as attributes of cluster 0xEF00 (.id the dp, .type Tuya's: 1 bool, 2 value, 4 enum); a sensor with a
    // battery in a cluster of its maker's (0x1234's 0xFC01) that has to be told to say it
    { "tenths", "_TZ3000_tenths", "TS011F", 1, { { 1, 0x0051, { 0, 3, 4, 5, 6, 0xB04, E } } }, { ON(1, 1), { 1, 0xB04, 0x50B, 0x29, 423 } } },
    { "valve", "_TZE200_madeup01", "TS0601", 3, { { 1, 0x0051, { 0, 4, 5, 0xEF00, E } } },
      { { 1, 0xEF00, 2, 2, 210 }, { 1, 0xEF00, 3, 2, 194 }, { 1, 0xEF00, 14, 2, 87 }, { 1, 0xEF00, 1, 4, 0 } } },
    { "dimmer", "_TZE200_madeup02", "TS0601", 1, { { 1, 0x0051, { 0, 4, 5, 0xEF00, E } } }, { { 1, 0xEF00, 1, 1, 0 }, { 1, 0xEF00, 2, 2, 600 } } },
    { "curtain", "_TZE200_madeup03", "TS0601", 1, { { 1, 0x0051, { 0, 4, 5, 0xEF00, E } } }, { { 1, 0xEF00, 2, 2, 0 }, { 1, 0xEF00, 3, 2, 0 } } },
    { "own", "Someone", "OWN-1", 3, { { 1, 0x0302, { 0, 3, 0x402, 0xFC01, E } } }, { { 1, 0x402, 0, 0x29, 2205 }, { 1, 0xFC01, 0x0010, 0x21, 640 }, { 1, 0xFC01, 0x0001, 0x20, 0 } } },
};
#define NKINDS (int)(sizeof KINDS / sizeof KINDS[0])
#define NA 14
typedef struct { char name[24]; const kind_t *k; uint64_t ieee; uint16_t nwk; bool in, wants, mute; int64_t v[NA]; uint8_t seq; uint32_t clock; } dev_t_;
static dev_t_ V[64];
static int nv;

// ----- the network -----

static bool started, stored, quick, failNext;
static int chan;
static double openTill, joinNext;
static struct { double at; zb_event_t e; } Q[160];
static int nq;
static void later(double in, const zb_event_t *e)
{
    if (nq == 160) { fprintf(stderr, "zb_fake: too much news\n"); return; }
    Q[nq].at = host_now() + (quick ? 0 : in); Q[nq++].e = *e;
}
bool zbp_supported(void) { return board_caps() & BOARD_CAP_RADIO; }
bool zbp_running(void) { return started; }
uint64_t zbp_ieee(void) { return 0x4048FDFFFE001122ull; }
static dev_t_ *by_nwk(uint16_t nwk) { for (int i = 0; i < nv; i++) if (V[i].in && V[i].nwk == nwk) return &V[i]; return NULL; }
static void join(dev_t_ *d, double in)
{
    d->wants = false; d->in = true;
    if (!d->nwk) d->nwk = (uint16_t)(0x2B00 + 0x111 * (d - V) + 1);
    later(in, &(zb_event_t){ .type = ZBE_HERE, .ieee = d->ieee, .nwk = d->nwk });
    later(in + 0.2, &(zb_event_t){ .type = ZBE_JOINED, .ieee = d->ieee, .nwk = d->nwk });
}
// `zb fuzz N`: N pieces of news made of chance, half of them near enough to real ones to be read a long way in
static int fuzzLeft;
static uint32_t rndx = 0x9E3779B9u;
static uint32_t rnd(void) { uint32_t x = rndx; x ^= x << 13; x ^= x >> 17; x ^= x << 5; return rndx = x; }
static void fuzz(zb_event_t *e)
{
    static const uint16_t CL[] = { 0, 1, 6, 8, 0x0A, 0x19, 0x20, 0x101, 0x102, 0x201, 0x300, 0x402, 0x405, 0x406, 0x500, 0x702, 0xB04, 0xFCC0, 0xEF00 };
    static const uint8_t KIND[] = { ZBE_DATA, ZBE_DATA, ZBE_DATA, ZBE_DATA, ZBE_DATA, ZBE_DATA, ZBE_ENDPOINTS, ZBE_CLUSTERS, ZBE_BOUND, ZBE_SENT, ZBE_HERE, ZBE_JOINED, ZBE_LEFT };
    static const uint8_t TYPE[] = { 0x10, 0x18, 0x19, 0x20, 0x21, 0x22, 0x25, 0x29, 0x2A, 0x30, 0x31, 0x39, 0x41, 0x42, 0x43, 0x44, 0x48, 0x4C, 0x51, 0xF0, 0xFF };
    static const uint8_t CMD[] = { 0x00, 0x01, 0x01, 0x04, 0x07, 0x0A, 0x0A, 0x0A, 0x0B };
    static const uint8_t TUYA[] = { 0x01, 0x02, 0x02, 0x05, 0x06, 0x24, 0x25 };
    const dev_t_ *d = nv ? &V[rnd() % (unsigned)nv] : NULL;
    memset(e, 0, sizeof *e);
    e->type = KIND[rnd() % sizeof KIND];
    e->nwk = d && rnd() % 8 ? d->nwk : (uint16_t)rnd();
    e->ieee = d && rnd() % 8 ? d->ieee : rnd() % 4 ? 0 : (uint64_t)rnd() << 32 | rnd();
    if (!e->ieee && e->type != ZBE_DATA) e->ieee = 0xA4C1380000000000ull | rnd() % 100;
    e->status = rnd() % 3 ? 0 : (uint8_t)rnd();
    e->ep = rnd() % 4 ? 1 + rnd() % 3 : (uint8_t)rnd();
    e->lqi = (uint8_t)rnd(); e->device = (uint16_t)rnd();
    e->cluster = rnd() % 8 ? CL[rnd() % (sizeof CL / 2)] : (uint16_t)rnd();
    e->len = rnd() % 3 ? (uint8_t)(rnd() % (ZB_DATA_MAX + 1)) : ZB_DATA_MAX;
    for (int i = 0; i < e->len; i++) e->data[i] = (uint8_t)rnd();
    if (e->type == ZBE_CLUSTERS) for (int i = 0; i + 1 < e->len; i += 2) { const uint16_t c = CL[rnd() % (sizeof CL / 2)]; e->data[i] = (uint8_t)c; e->data[i + 1] = c >> 8; }
    if (e->type != ZBE_DATA || e->len < 3 || !(rnd() % 4)) return;
    uint8_t *p = e->data, *const end = p + e->len;
    if (e->cluster == 0xEF00) {                                                                    // data points, their lengths mostly right
        *p++ = 0x09; p++; *p++ = TUYA[rnd() % sizeof TUYA]; p += 2;
        while (end - p > 8) {
            const int t = rnd() % 6, len = t == 2 ? 4 : t == 1 || t == 4 ? 1 : t == 5 ? 1 << rnd() % 3 : (int)(rnd() % 8);
            *p++ = (uint8_t)(rnd() % 16); *p++ = (uint8_t)t; *p++ = rnd() % 8 ? 0 : (uint8_t)rnd(); *p++ = (uint8_t)(rnd() % 8 ? len : (int)rnd());
            p += len;
        }
        return;
    }
    *p++ = (rnd() % 3 ? 0x08 : 0x09) | (rnd() & 0x10); p++; *p = CMD[rnd() % sizeof CMD];          // a header that is one
    for (const uint8_t cmd = *p++; end - p > 6 && (cmd == 1 || cmd == 0x0A); p += rnd() % 5) {     // … and values, some whole
        *p++ = (uint8_t)(rnd() % 40); *p++ = rnd() % 4 ? 0 : 0x05;
        if (cmd == 1) *p++ = rnd() % 5 ? 0 : 0x86;
        *p++ = TYPE[rnd() % sizeof TYPE];
    }
}
bool zbp_next(zb_event_t *e)
{
    if (started && fuzzLeft > 0 && (fuzzLeft-- % 50)) { fuzz(e); return true; }         // (one in fifty is the queue's own)
    const double t = host_now();
    if (openTill > 0 && t >= openTill) { openTill = 0; later(0, &(zb_event_t){ .type = ZBE_PERMIT }); }
    if (openTill > 0 && t >= joinNext)
        for (int i = 0; i < nv; i++) if (V[i].wants) { join(&V[i], 0.4); joinNext = t + (quick ? 0 : 1.5); break; }
    int k = -1;
    for (int i = 0; i < nq; i++) if (Q[i].at <= t && (k < 0 || Q[i].at < Q[k].at)) k = i;
    if (k < 0) return false;
    *e = Q[k].e;
    memmove(&Q[k], &Q[k + 1], (size_t)(nq - k - 1) * sizeof Q[0]);
    nq--;
    return true;
}
fig_err_t zbp_start(int channel)
{
    fig__radio_taken = started = true;
    if (failNext) { failNext = false; later(0.3, &(zb_event_t){ .type = ZBE_FAILED, .status = (uint8_t)FIG_ERR_IO }); return FIG_OK; }
    if (!channel && !stored) { later(0.3, &(zb_event_t){ .type = ZBE_FAILED, .status = (uint8_t)FIG_ERR_NOT_FOUND }); return FIG_OK; }
    if (channel) chan = channel;
    stored = true;
    later(channel ? 1.5 : 0.5, &(zb_event_t){ .type = ZBE_UP, .channel = (uint8_t)chan, .pan = 0x5A17 });
    return FIG_OK;
}
fig_err_t zbp_permit(int s)
{
    openTill = s ? host_now() + s : 0; joinNext = host_now() + (quick ? 0 : 1);
    later(0.05, &(zb_event_t){ .type = ZBE_PERMIT, .status = (uint8_t)s });
    return FIG_OK;
}
void zbp_reset(void) { started = stored = false; fig__radio_taken = false; openTill = 0; nq = 0; for (int i = 0; i < nv; i++) V[i].in = false; }

// ----- what a device answers -----

static void data(dev_t_ *d, uint8_t ep, uint16_t cluster, const uint8_t *b, int n, double in)
{
    zb_event_t e = { .type = ZBE_DATA, .ieee = d->ieee, .nwk = d->nwk, .ep = ep, .cluster = cluster, .lqi = (uint8_t)(255 - 23 * (d - V) % 200), .len = (uint8_t)n };
    memcpy(e.data, b, (size_t)n);
    later(in, &e);
}
static int size_of(uint8_t type) { return type == 0x10 || type == 0x18 || type == 0x20 || type == 0x30 ? 1 : type == 0x2A || type == 0x22 ? 3 : type == 0x2B || type == 0x23 ? 4 : type == 0x25 ? 6 : 2; }
static uint8_t *value(uint8_t *p, uint8_t type, int64_t v) { *p++ = type; for (int i = 0; i < size_of(type); i++) *p++ = (uint8_t)(v >> (8 * i)); return p; }
static int find(const dev_t_ *d, uint8_t ep, uint16_t cluster, uint16_t id)
{
    for (int i = 0; i < NA; i++) if (d->k->a[i].type && d->k->a[i].ep == ep && d->k->a[i].cluster == cluster && d->k->a[i].id == id) return i;
    return -1;
}
static void tuya_says(dev_t_ *d, int i, uint8_t cmd, double in)            // a data point
{
    const fattr_t *a = &d->k->a[i];
    uint8_t b[16] = { 0x09, ++d->seq, cmd, 0, d->seq, (uint8_t)a->id, a->type, 0, a->type == 2 ? 4 : 1 };
    int n = 9;
    if (a->type == 2) for (int k = 24; k >= 0; k -= 8) b[n++] = (uint8_t)(d->v[i] >> k); else b[n++] = (uint8_t)d->v[i];
    data(d, a->ep, 0xEF00, b, n, in);
}
static void report(dev_t_ *d, int i, double in)
{
    const fattr_t *a = &d->k->a[i];
    uint8_t b[16], *p = b;
    if (!d->in || d->mute) return;
    if (a->cluster == 0xEF00) { tuya_says(d, i, 0x02, in); return; }
    if (a->cluster == 0x500) {                                            // (an alarm sensor says it as a command)
        const uint8_t s[] = { 0x09, ++d->seq, 0x00, (uint8_t)d->v[i], (uint8_t)(d->v[i] >> 8), 0, 1, 0, 0 };
        data(d, a->ep, a->cluster, s, sizeof s, in);
        return;
    }
    *p++ = 0x18; *p++ = ++d->seq; *p++ = 0x0A; *p++ = (uint8_t)a->id; *p++ = a->id >> 8;
    p = value(p, a->type, d->v[i]);
    data(d, a->ep, a->cluster, b, (int)(p - b), in);
}
static void set_v(dev_t_ *d, uint8_t ep, uint16_t cluster, uint16_t id, int64_t v, double in)
{
    const int i = find(d, ep, cluster, id);
    if (i < 0) return;
    d->v[i] = v;
    report(d, i, in);
}
static void command(dev_t_ *d, uint8_t ep, uint16_t cluster, uint8_t cmd, const uint8_t *p, int n)
{
    int i;
    if (cluster == 6 && cmd <= 2 && (i = find(d, ep, 6, 0)) >= 0) set_v(d, ep, 6, 0, cmd == 2 ? !d->v[i] : cmd, 0.1);
    if (cluster == 8 && cmd == 4 && n >= 3) { set_v(d, ep, 8, 0, p[0], 0.5); set_v(d, ep, 6, 0, p[0] > 0, 0.5); }
    if (cluster == 0x300 && cmd == 0x0A && n >= 4) set_v(d, ep, 0x300, 7, p[0] | p[1] << 8, 0.5);
    if (cluster == 0xEF00 && cmd == 0x00)                                      // data points set: said again, as they are now
        for (p += 2, n -= 2; n >= 4;) {
            const int len = p[2] << 8 | p[3];
            if (n - 4 < len || (i = find(d, ep, 0xEF00, p[0])) < 0 || d->k->a[i].type != p[1] || len != (p[1] == 2 ? 4 : 1)) return;
            int32_t v = 0;
            for (int k = 0; k < len; k++) v = (int32_t)((uint32_t)v << 8 | p[4 + k]);
            d->v[i] = v;
            tuya_says(d, i, 0x01, 0.3);
            if (!strcmp(d->k->kind, "curtain") && p[0] == 2) { d->v[1] = v; tuya_says(d, 1, 0x02, 3); }        // (it gets there)
            p += 4 + len; n -= 4 + len;
        }
    if (cluster == 0xEF00 && cmd == 0x03) for (i = 0; i < NA && d->k->a[i].type; i++) tuya_says(d, i, 0x02, 0.1 + 0.05 * i);
    if (cluster == 0xEF00 && cmd == 0x24) d->clock = n == 10 && !p[1] && p[0] == 8 ? (uint32_t)p[2] << 24 | p[3] << 16 | p[4] << 8 | p[5] : 1;
    if (cluster == 0x102) set_v(d, ep, 0x102, 8, cmd == 0 ? 0 : cmd == 1 ? 100 : n ? p[0] : 0, 3);
}
fig_err_t zbp_send(uint16_t nwk, uint8_t ep, uint16_t cluster, const uint8_t *f, int n)
{
    dev_t_ *d = by_nwk(nwk);
    const bool ok = d && !d->mute;
    later(ok ? 0.02 : 1.0, &(zb_event_t){ .type = ZBE_SENT, .nwk = nwk, .ep = ep, .cluster = cluster, .status = ok ? 0 : 0xA7 });
    if (!ok || n < 3) return FIG_OK;
    uint8_t b[ZB_DATA_MAX], *p = b, plain[ZB_DATA_MAX];
    uint16_t maker = 0;
    if (f[0] & 4 && n >= 5) { maker = f[1] | f[2] << 8; plain[0] = f[0] & ~4; memcpy(plain + 1, f + 3, (size_t)n - 3); f = plain; n -= 2; }     // (a maker's: read like the rest)
    const uint8_t *a = f + 3, *end = f + n;
    *p++ = 0x18; *p++ = f[1];
    if (cluster == 0xFC01 && maker != 0x1234) return FIG_OK;
    if ((f[0] & 3) == 1) {
        if (f[0] & 8) return FIG_OK;                                       // (our answers as a server: heard)
        command(d, ep, cluster, f[2], a, (int)(end - a));
        if (f[0] & 0x10) return FIG_OK;
        *p++ = 0x0B; *p++ = f[2]; *p++ = 0;
    } else if (f[2] == 0x00) {                                             // read
        *p++ = 0x01;
        for (; end - a >= 2; a += 2) {
            const uint16_t id = a[0] | a[1] << 8;
            *p++ = a[0]; *p++ = a[1];
            const char *s = cluster ? NULL : id == 4 ? d->k->maker : id == 5 ? d->k->model : NULL;
            const int i = find(d, ep, cluster, id);
            if (s) { *p++ = 0; *p++ = 0x42; *p++ = (uint8_t)strlen(s); memcpy(p, s, strlen(s)); p += strlen(s); }
            else if (!cluster && id == 0) { *p++ = 0; *p++ = 0x20; *p++ = 3; }
            else if (!cluster && id == 7) { *p++ = 0; *p++ = 0x30; *p++ = d->k->power; }
            else if (i >= 0) { *p++ = 0; p = value(p, d->k->a[i].type, d->v[i]); }
            else *p++ = 0x86;
        }
    } else if (f[2] == 0x02) {                                             // write
        *p++ = 0x04; *p++ = 0;
        if (end - a >= 4) { const int hi = end - a >= 5 ? a[4] << 8 : 0; set_v(d, ep, cluster, a[0] | a[1] << 8, a[2] == 0x29 ? (int16_t)(a[3] | hi) : a[3] | hi, 0.4); }
    } else if (f[2] == 0x06) { *p++ = 0x07; *p++ = 0; }                    // how to report: as you say
    else return FIG_OK;
    data(d, ep, cluster, b, (int)(p - b), 0.05);
    return FIG_OK;
}
fig_err_t zbp_endpoints(uint16_t nwk)
{
    dev_t_ *d = by_nwk(nwk);
    if (!d || d->mute) return FIG_OK;
    zb_event_t e = { .type = ZBE_ENDPOINTS, .nwk = nwk };
    for (int i = 0; i < 3 && d->k->ep[i].ep; i++) e.data[e.len++] = d->k->ep[i].ep;
    later(0.05, &e);
    return FIG_OK;
}
fig_err_t zbp_clusters(uint16_t nwk, uint8_t ep)
{
    dev_t_ *d = by_nwk(nwk);
    if (!d || d->mute) return FIG_OK;
    for (int i = 0; i < 3; i++) {
        const fend_t *x = &d->k->ep[i];
        if (x->ep != ep) continue;
        zb_event_t e = { .type = ZBE_CLUSTERS, .nwk = nwk, .ep = ep, .device = x->device };
        for (int c = 0; x->in[c] != E; c++) { e.data[e.len++] = (uint8_t)x->in[c]; e.data[e.len++] = x->in[c] >> 8; }
        later(0.05, &e);
    }
    return FIG_OK;
}
fig_err_t zbp_bind(uint64_t ieee, uint16_t nwk, uint8_t ep, uint16_t cluster)
{
    dev_t_ *d = by_nwk(nwk);
    if (d && !d->mute && d->ieee == ieee) later(0.05, &(zb_event_t){ .type = ZBE_BOUND, .nwk = nwk, .ep = ep, .cluster = cluster });
    return FIG_OK;
}
fig_err_t zbp_leave(uint64_t ieee, uint16_t nwk)
{
    dev_t_ *d = by_nwk(nwk);
    if (d && d->ieee == ieee && !d->mute) { d->in = false; later(0.1, &(zb_event_t){ .type = ZBE_LEFT, .ieee = ieee, .nwk = nwk }); }
    return FIG_OK;
}

// ----- the scenario's words -----

static const struct { const char *word; uint16_t cluster, id; float scale; } WHAT[] = {
    { "on", 6, 0, 1 }, { "level", 8, 0, 1 }, { "mireds", 0x300, 7, 1 }, { "pos", 0x102, 8, 1 }, { "target", 0x201, 0x12, 100 }, { "temp", 0x402, 0, 100 }, { "temp", 0x201, 0, 100 },
    { "humidity", 0x405, 0, 100 }, { "motion", 0x406, 0, 1 }, { "alarm", 0x500, 2, 1 }, { "power", 0xB04, 0x50B, 1 }, { "battery", 1, 0x21, 2 }, { "energy", 0x702, 0, 1 }, { "own", 0xFC01, 0x10, 10 }, { "told", 0xFC01, 1, 1 },
};
static int attr_of(const dev_t_ *d, const char *word, float *scale)      // "on.2": its second endpoint
{
    char w[16];
    snprintf(w, sizeof w, "%s", word);
    if (!strncmp(w, "dp", 2)) {                                                // "dp14": a data point
        *scale = 1;
        for (int i = 0; i < NA; i++) if (d->k->a[i].type && d->k->a[i].cluster == 0xEF00 && d->k->a[i].id == atoi(w + 2)) return i;
        return -1;
    }
    char *dot = strchr(w, '.');
    const int ep = dot ? atoi(dot + 1) : 0;
    if (dot) *dot = 0;
    for (int k = 0; k < (int)(sizeof WHAT / sizeof WHAT[0]); k++) {
        if (strcmp(WHAT[k].word, w)) continue;
        for (int i = 0; i < NA; i++) if (d->k->a[i].type && d->k->a[i].cluster == WHAT[k].cluster && d->k->a[i].id == WHAT[k].id && (!ep || d->k->a[i].ep == ep)) { *scale = WHAT[k].scale; return i; }
    }
    return -1;
}
/// False: the line can't be read. *why: a check that failed.
bool host_zb(const char *args, char *why, size_t whyn)
{
    char w[16] = "", a[24] = "", b[24] = "";
    float v = 0, scale = 1;
    const int n = sscanf(args, "%15s %23s %23s %f", w, a, b, &v);
    if (!strcmp(w, "quick")) { quick = !strcmp(a, "on"); return true; }
    if (!strcmp(w, "fail")) { failNext = true; return true; }
    if (!strcmp(w, "fuzz")) { fuzzLeft = atoi(a); if (n > 2) rndx ^= (uint32_t)atoi(b) * 0x01000193u; return fuzzLeft > 0; }
    if (!strcmp(w, "restart")) { extern void zb__restart(void); nq = 0; openTill = 0; started = fig__radio_taken = false; zb__restart(); return true; }
    if (!strcmp(w, "add")) {
        for (int k = 0; k < NKINDS; k++) {
            if (strcmp(KINDS[k].kind, a) || nv == 64) continue;
            dev_t_ *d = &V[nv];
            memset(d, 0, sizeof *d);
            snprintf(d->name, sizeof d->name, "%s", n < 3 ? a : b);         // (no name: its kind's)
            d->k = &KINDS[k]; d->ieee = 0x00158D0001000000ull + 0x10203u * (unsigned)(nv + 1); d->wants = true;
            for (int i = 0; i < NA; i++) d->v[i] = KINDS[k].a[i].v;
            nv++;
            return true;
        }
        return false;
    }
    dev_t_ *d = NULL;
    for (int i = 0; i < nv; i++) if (!strcmp(V[i].name, a)) d = &V[i];
    if (!d) return false;
    if (!strcmp(w, "place")) {
        char id[24], what[64], *bar;
        const char *p = strstr(args, a) + strlen(a);
        snprintf(id, sizeof id, "zb:%016llx", (unsigned long long)d->ieee);
        snprintf(what, sizeof what, "%s", p + strspn(p, " "));
        if (!(bar = strchr(what, '|')) || !fig_thing(id)) { snprintf(why, whyn, "it isn't in the home, or no ROOM|CALLED"); return false; }
        *bar = 0;
        fig_thing_name(id, bar[1] ? bar + 1 : NULL, what);
        return true;
    }
    if (!strcmp(w, "mute")) d->mute = true;
    else if (!strcmp(w, "unmute")) { d->mute = false; if (d->in) later(0.1, &(zb_event_t){ .type = ZBE_HERE, .ieee = d->ieee, .nwk = d->nwk }); }
    else if (!strcmp(w, "leave")) { d->in = false; later(0.1, &(zb_event_t){ .type = ZBE_LEFT, .ieee = d->ieee, .nwk = d->nwk }); }
    else if (!strcmp(w, "again")) { d->in = false; d->nwk ^= 0x4000; d->wants = true; }           // reset by its button: it wants to join anew
    else if (!strcmp(w, "press")) { const int i = attr_of(d, "on", &scale); if (i < 0) return false; d->v[i] = !d->v[i]; report(d, i, 0.02); }
    else if (!strcmp(w, "asks") && !strcmp(b, "time")) { const uint8_t q[] = { 0x09, ++d->seq, 0x24, 0, 8 }; d->clock = 0; data(d, 1, 0xEF00, q, sizeof q, 0.02); }
    else if (!strcmp(w, "is") && !strcmp(b, "clock")) { extern time_t host_time(time_t *); const long off = (long)d->clock - (long)host_time(NULL); if (labs(off) > 60) snprintf(why, whyn, "%s's clock is %ld s off", a, off); }
    else if (!strcmp(w, "say") || !strcmp(w, "is")) {
        const int i = attr_of(d, b, &scale);
        if (i < 0 || n < 4) return false;
        const int64_t x = llroundf(v * scale);
        if (w[0] == 's') { d->v[i] = x; if (d->k->a[i].cluster != 0x702) report(d, i, 0.02); }           // (a counter waits to be read)
        else if (d->v[i] != x) snprintf(why, whyn, "%s's %s is %g", a, b, (double)d->v[i] / scale);
    } else return false;
    return true;
}
