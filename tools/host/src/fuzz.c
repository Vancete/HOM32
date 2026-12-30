// `make fuzz` (in make test): the parsers that read flash at boot, fed malformed images under AddressSanitizer and
// UndefinedBehaviorSanitizer — the core-dump parser (core/cdinfo.c: torn, stale, truncated and hostile dumps, with and
// without a matching checksum) and the store's open (core/store.c: random sectors with valid headers and records,
// random cuts) — and the drivers' files (hub/drivers_read.c), which come from anybody,
// and what a server says (core/sse.c) with the web's orders in it (hub/orders.c). Every read must stay inside the partition, every parse end in bounded steps, and a dump count as this
// firmware's only when it's whole. A failure prints the seed.
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cdinfo.h"
#include "esp_rom_crc.h"
#include "fig_err.h"
#include "fig_things.h"
#include "hub/drivers.h"
#include "hub/orders.h"
#include "sse.h"
#include "part.h"
#include "store.h"

uint32_t esp_rom_crc32_le(uint32_t crc, const uint8_t *buf, uint32_t len)
{
    static uint32_t T[256];
    if (!T[1]) for (uint32_t i = 0; i < 256; i++) { uint32_t c = i; for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320u & -(c & 1)); T[i] = c; }
    crc = ~crc;
    while (len--) crc = T[(crc ^ *buf++) & 0xff] ^ (crc >> 8);
    return ~crc;
}
void *heap_caps_malloc(size_t n, uint32_t caps) { (void)caps; return malloc(n ? n : 1); }
void *heap_caps_calloc(size_t n, size_t size, uint32_t caps) { (void)caps; return calloc(n ? n : 1, size ? size : 1); }
void *heap_caps_realloc(void *p, size_t n, uint32_t caps) { (void)caps; return realloc(p, n ? n : 1); }
void heap_caps_free(void *p) { free(p); }
bool part_bulk(bool on) { (void)on; return true; }

static uint64_t rng = 1;
static uint32_t rnd(void) { rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17; return (uint32_t)(rng >> 11); }
static int fails;
#define FAIL(...) do { fails++; printf("FAIL "); printf(__VA_ARGS__); printf("\n"); } while (0)

// ----- the core dump -----

typedef struct { uint8_t *img; uint32_t size; long reads, outside; } img_t;
static bool i_read(void *c, uint32_t at, void *b, uint32_t n)
{
    img_t *m = c;
    m->reads++;
    if (at > m->size || n > m->size - at) { m->outside++; return false; }
    memcpy(b, m->img + at, n);
    return true;
}

static const char SHA[] = "a73fbda6f";              // a 9-character prefix, as CONFIG_APP_RETRIEVE_LEN_ELF_SHA=9 writes it
static void put32(uint8_t *p, uint32_t v) { memcpy(p, &v, 4); }
static void put16(uint8_t *p, uint16_t v) { memcpy(p, &v, 2); }
static uint32_t note(uint8_t *p, const char *name, uint32_t type, const uint8_t *desc, uint32_t dlen)
{
    uint32_t nl = (uint32_t)strlen(name) + 1, nal = (nl + 3) & ~3u, dal = (dlen + 3) & ~3u;
    put32(p, nl); put32(p + 4, dlen); put32(p + 8, type);
    memset(p + 12, 0, nal + dal);
    memcpy(p + 12, name, nl); memcpy(p + 12 + nal, desc, dlen);
    return 12 + nal + dal;
}
/// A dump as ESP-IDF 5.5 writes one: header, ELF core (a PT_NOTE with both notes, a PT_LOAD of a stack), CRC-32.
static uint32_t make_dump(uint8_t *d, uint32_t cap, uint32_t tcb, bool isr, const char *sha)
{
    memset(d, 0xff, cap);
    uint32_t e = 24, ph = e + 52, notes = ph + 2 * 32;
    uint8_t info[4 + 66] = { 0 }, extra[4 + 8 * 2 + 8 * 8 + 4] = { 0 };
    put32(info, 0x00010203); memcpy(info + 4, sha, strlen(sha));
    put32(extra, tcb); put32(extra + sizeof extra - 4, isr);
    uint32_t n = notes;
    n += note(d + n, "ESP_CORE_DUMP_INFO", 8266, info, sizeof info);
    n += note(d + n, "ESP_EXTRA_INFO", 677, extra, sizeof extra);
    uint32_t load = n, lsz = 512;
    for (uint32_t i = 0; i < lsz; i++) d[load + i] = (uint8_t)i;
    uint32_t end = load + lsz, len = end + 4;
    // the header
    put32(d, len); put32(d + 4, 0x0102); put32(d + 8, 3); put32(d + 12, 0x158); put32(d + 16, 2); put32(d + 20, 2);
    // the ELF header
    memset(d + e, 0, 52);
    memcpy(d + e, "\x7f" "ELF", 4); d[e + 4] = 1; d[e + 5] = 1; d[e + 6] = 1;
    put16(d + e + 16, 4); put16(d + e + 18, 94); put32(d + e + 20, 1); put32(d + e + 28, ph - e);
    put16(d + e + 40, 52); put16(d + e + 42, 32); put16(d + e + 44, 2);
    // PT_NOTE, PT_LOAD
    uint32_t p0[8] = { 4, notes - e, 0, 0, load - notes, load - notes, 0, 4 };
    uint32_t p1[8] = { 1, load - e, 0x3fc00000, 0x3fc00000, lsz, lsz, 6, 4 };
    memcpy(d + ph, p0, 32); memcpy(d + ph + 32, p1, 32);
    put32(d + len - 4, esp_rom_crc32_le(0, d, len - 4));
    return len;
}
static void recrc(uint8_t *d, uint32_t size)
{
    uint32_t len; memcpy(&len, d, 4);
    if (len >= 8 && len <= size) put32(d + len - 4, esp_rom_crc32_le(0, d, len - 4));
}

static void fuzz_cdinfo(int iters)
{
    enum { SIZE = 0x8000 };
    static uint8_t base[SIZE], img[SIZE];
    img_t m = { img, SIZE };
    cdinfo_src_t src = { i_read, &m, SIZE };
    cdinfo_t o;
    uint32_t len = make_dump(base, SIZE, 0x3fcb1234, false, SHA);
    memcpy(img, base, SIZE);
    cdinfo_status_t st = cdinfo_parse(&src, "a73fbda6ff417062265a29aaa36c9334c7b8b6b5bd2f8cd827e20dac0c2daafc", &o);
    if (st != CDINFO_OK || o.tcb != 0x3fcb1234 || o.isr || strcmp(o.sha, SHA) || o.size != len) FAIL("a whole dump: status %d tcb %08x sha %s", st, o.tcb, o.sha);
    if (cdinfo_parse(&src, "0123456789abcdef", &o) != CDINFO_OTHER_FW) FAIL("another firmware's dump");
    make_dump(img, SIZE, 0x3fcb1234, true, SHA);
    if (cdinfo_parse(&src, SHA, &o) != CDINFO_OK || !o.isr) FAIL("an interrupt's dump");
    memcpy(img, base, SIZE); put16(img + 24 + 18, 243); recrc(img, SIZE);           // (the ESP32-C6's: RISC-V)
    if (cdinfo_parse(&src, SHA, &o) != CDINFO_OK || o.tcb != 0x3fcb1234) FAIL("a RISC-V dump");
    put16(img + 24 + 18, 40); recrc(img, SIZE);
    if (cdinfo_parse(&src, SHA, &o) == CDINFO_OK) FAIL("a dump of neither chip read as ours");
    memset(img, 0xff, SIZE);
    if (cdinfo_parse(&src, SHA, &o) != CDINFO_NONE) FAIL("an erased partition is no dump");
    // a torn dump: the write stopped at every 64th byte (the rest erased)
    for (uint32_t cut = 0; cut < len; cut += 64) {
        memcpy(img, base, SIZE); memset(img + cut, 0xff, SIZE - cut);
        if (cut < len && cdinfo_parse(&src, SHA, &o) == CDINFO_OK) FAIL("a dump torn at %u read as whole", cut);
    }
    // wraps: offsets near 2^32
    static const uint32_t EVIL[] = { 0, 1, 3, 4, 12, 0x7fffffff, 0x80000000, 0xfffffff0, 0xfffffffc, 0xffffffff, SIZE, SIZE - 4 };
    static const uint32_t AT[] = { 24 + 28, 24 + 44, 24 + 52 + 4, 24 + 52 + 16, 24 + 52 + 32 + 4, 24 + 52 + 64, 24 + 52 + 64 + 4 };
    int evil = 0;
    for (size_t a = 0; a < sizeof AT / sizeof AT[0]; a++)
        for (size_t v = 0; v < sizeof EVIL / sizeof EVIL[0]; v++) {
            memcpy(img, base, SIZE); put32(img + AT[a], EVIL[v]); recrc(img, SIZE);
            m.reads = m.outside = 0;
            cdinfo_parse(&src, SHA, &o);
            if (m.outside || m.reads > 2000) FAIL("evil field at %u = %08x: %ld reads, %ld outside", AT[a], EVIL[v], m.reads, m.outside);
            evil++;
        }
    // random mutations: bytes, words, runs of 0x00/0xff, the length; half of them with the checksum made right again
    // (so the ELF and note parsing see the garbage)
    long ok = 0, bad = 0, other = 0, none = 0;
    for (int it = 0; it < iters; it++) {
        uint32_t seed = (uint32_t)rng;
        memcpy(img, base, SIZE);
        int k = 1 + (int)(rnd() % 8);
        for (int j = 0; j < k; j++) {
            uint32_t at = rnd() % (len + 64);
            switch (rnd() % 6) {
            case 0: img[at] ^= (uint8_t)(1u << (rnd() % 8)); break;
            case 1: img[at] = (uint8_t)rnd(); break;
            case 2: if (at + 4 <= SIZE) put32(img + at, rnd() % 3 == 0 ? 0xffffffffu - rnd() % 64 : rnd()); break;
            case 3: memset(img + at, rnd() & 1 ? 0xff : 0, (SIZE - at) < 64 ? SIZE - at : 64); break;
            case 4: put32(img, rnd() % 3 ? len + (rnd() % 64) - 32 : rnd()); break;
            case 5: if (at + 2 <= SIZE) put16(img + at, (uint16_t)rnd()); break;
            }
        }
        bool fixed = rnd() & 1;
        if (fixed) recrc(img, SIZE);
        m.reads = m.outside = 0;
        st = cdinfo_parse(&src, SHA, &o);
        if (m.outside || m.reads > 4000) { FAIL("seed %u: %ld reads, %ld outside the partition", seed, m.reads, m.outside); break; }
        if (!fixed && st == CDINFO_OK && memcmp(img, base, len)) {
            uint32_t l2; memcpy(&l2, img, 4);
            uint32_t c2; if (l2 >= 8 && l2 <= SIZE) { memcpy(&c2, img + l2 - 4, 4); if (c2 != esp_rom_crc32_le(0, img, l2 - 4)) FAIL("seed %u: a dump whose checksum fails read as whole", seed); }
        }
        ok += st == CDINFO_OK; bad += st == CDINFO_BAD; other += st == CDINFO_OTHER_FW; none += st == CDINFO_NONE;
    }
    printf("fuzz: cdinfo %d images (%d hostile fields): %ld whole, %ld bad, %ld another firmware's, %ld none; no read outside, every parse bounded\n",
           iters + evil, evil, ok, bad, other, none);
}

// ----- the store's open -----

typedef struct { uint8_t *img; uint32_t size; } fl_t;
static bool f_read(void *c, uint32_t a, void *b, size_t n) { fl_t *f = c; if (a > f->size || n > f->size - a) { fails++; printf("FAIL store read outside: %u+%zu\n", a, n); return false; } memcpy(b, f->img + a, n); return true; }
static bool f_write(void *c, uint32_t a, const void *b, size_t n) { fl_t *f = c; if (a > f->size || n > f->size - a) { fails++; printf("FAIL store write outside\n"); return false; } for (size_t i = 0; i < n; i++) f->img[a + i] &= ((const uint8_t *)b)[i]; return true; }
static bool f_erase(void *c, uint32_t a) { fl_t *f = c; if (a % 4096 || a > f->size - 4096) return false; memset(f->img + a, 0xff, 4096); return true; }

static void fuzz_store(int iters)
{
    enum { NS = 24, SZ = NS * 4096 };
    static uint8_t img[SZ], base[SZ];
    fl_t F = { img, SZ };
    part_t p = { f_read, f_write, f_erase, &F, SZ };
    // a real store first: transactions, singles, deletes, a clear, collection
    memset(img, 0xff, SZ);
    fstore_t *s = fstore_open(&p);
    static uint8_t v[3000];
    for (int i = 0; i < 300; i++) {
        char k[16], k2[16]; snprintf(k, 16, "k%d", i % 37); snprintf(k2, 16, "j%d", i % 11);
        memset(v, i, sizeof v);
        fstore_op_t ops[3] = { { FSTORE_PUT, k, v, (uint32_t)(i * 37 % 3000) }, { FSTORE_PUT, k2, v, 100 }, { FSTORE_DEL, "k3", NULL, 0 } };
        fstore_commit(s, i % 3 ? "a" : "b", 0, ops, 1 + i % 3);
        if (i % 97 == 0) { fstore_op_t c = { FSTORE_CLEAR, NULL, NULL, 0 }; fstore_commit(s, "b", 0, &c, 1); }
        if (i % 13 == 0) fstore_gc_idle(s, 1000);
    }
    fstore_close(s);
    memcpy(base, img, SZ);
    long opened = 0;
    for (int it = 0; it < iters; it++) {
        uint32_t seed = (uint32_t)rng;
        memcpy(img, base, SZ);
        int k = 1 + (int)(rnd() % 6);
        for (int j = 0; j < k; j++) {
            uint32_t sec = rnd() % NS, at = sec * 4096 + rnd() % 4096;
            switch (rnd() % 5) {
            case 0: img[at] ^= (uint8_t)(1u << (rnd() % 8)); break;
            case 1: if (at + 4 <= SZ) put32(img + at, rnd() % 2 ? 0xffffffffu : rnd()); break;
            case 2: memset(img + sec * 4096 + 2048 * (rnd() % 2), 0xff, 2048); break;          // a half-erased sector
            case 3: memcpy(img + sec * 4096, img + (rnd() % NS) * 4096, 16); break;             // a header from elsewhere
            case 4: {                                                                           // a record with a valid CRC, hostile fields
                uint32_t off = 16 + (rnd() % 64) * 4, len = rnd() % 5 ? rnd() % 64 : rnd() % 4096;
                if (sec * 4096 + off + 12 + ((len + 3) & ~3u) > SZ || off + 12 + ((len + 3) & ~3u) > 4096) break;
                uint8_t *h = img + sec * 4096 + off;
                h[0] = (uint8_t)len; h[1] = (uint8_t)(len >> 8); h[2] = (uint8_t)(1 + rnd() % 6); h[3] = (uint8_t)(rnd() % 2);
                put32(h + 4, rnd() % 4 ? rnd() % 1000 : rnd());
                for (uint32_t i = 0; i < len; i++) h[12 + i] = (uint8_t)(rnd() % 3 ? rnd() % 40 : rnd());
                uint32_t crc = esp_rom_crc32_le(esp_rom_crc32_le(0, h, 8), h + 12, len);
                put32(h + 8, crc);
            } break;
            }
        }
        s = fstore_open(&p);
        if (!s) continue;
        opened++;
        // what's there reads, and it still takes a commit and reopens
        for (int i = 0; i < 37; i++) { char kk[16]; snprintf(kk, 16, "k%d", i); fstore_get(s, "a", kk, v, sizeof v); }
        int one = 1;
        fstore_op_t o = { FSTORE_PUT, "after", &one, 4 };
        int r = fstore_commit(s, "z", 0, &o, 1);
        fstore_close(s);
        s = fstore_open(&p);
        if (s && r == FIG_OK) { int got = 0; if (fstore_get(s, "z", "after", &got, 4) != 4 || got != 1) FAIL("seed %u: a commit after a damaged open didn't survive a reopen", seed); }
        fstore_close(s);
    }
    printf("fuzz: store %d damaged images opened (%ld opened, then a commit and a reopen each)\n", iters, opened);
}

// ----- a driver's file -----

static drv_t *drv_exact(const char *s, int n, drv_error_t *e)      // from a block of just that size: a byte too far is seen
{
    char *b = malloc(n ? (size_t)n : 1);
    memcpy(b, s, (size_t)n);
    drv_t *d = drv_read(b, n, e);
    free(b);
    return d;
}
static void drv_cases(void)
{
    static const struct { const char *text; int line; } T[] = {        // line: of its mistake; 0: of none; -1: the file as a whole
        { "model A\npower scale 0.1", 0 }, { "\xEF\xBB\xBF" "model A B\r\nkind plug\r\n", 0 }, { "  model A   # whose\n#\n\ndp 0x10 on invert write # its switch\n", 0 },
        { "model A\ndp 1 level scale 0.1 write\ndp 2 level\n", 0 }, { "model A\nattr 0x0201 0x4015 maker 0x1246 target scale 0.01 write s16\n", 0 },
        { "model A\non-join write 6 0 s8 -128 maker 4447\n", 0 }, { "model A\nclock 2000\nkind thermostat\n", 0 },
        { "", -1 }, { "power scale 0.1\n", -1 }, { "model A\n", -1 }, { "model A\nmaker B\nclock 2000", -1 }, { "model A\n\n#\nmodel B\n", 4 }, { "model\n", 1 },
        { "model A\npower\n", 2 }, { "model A\npower scale\n", 2 }, { "model A\npower scale 0\n", 2 }, { "model A\npower scale 0,1\n", 2 }, { "model A\npower scale 1e3\n", 2 },
        { "model A\npower invert\n", 2 }, { "model A\non scale 2\n", 2 }, { "model A\npower write\n", 2 }, { "model A\ndp 5 power write\n", 2 }, { "model A\ndp 5 power ignore\n", 2 },
        { "model A\ndp 0 on\n", 2 }, { "model A\ndp 256 on\n", 2 }, { "model A\ndp on 1\n", 2 }, { "model A\ndp 1\n", 2 }, { "model A\ndp 1 colour\n", 2 }, { "model A\ndp 1 on\ndp 1 on\n", 3 },
        { "model A\ndp 1 on write\ndp 2 on write\n", 3 }, { "model A\nattr 0x10000 0 on\n", 2 }, { "model A\nattr 6 0 on write\n", 2 }, { "model A\nattr 6 0 on write u7\n", 2 },
        { "model A\nattr 6 maker 1 on\n", 2 }, { "model A\non-join read 6 0 u8 1\n", 2 }, { "model A\non-join write 6 0 u8 256\n", 2 }, { "model A\non-join write 6 0 bool 1 now\n", 2 },
        { "model A\nkind lamp\n", 2 }, { "model A\nkind light bright\n", 2 }, { "model A\nclock 1999\n", 2 }, { "model A\nsay hello\n", 2 }, { "model A\npower scale 0.1\x01\n", 2 },
    };
    for (int i = 0; i < (int)(sizeof T / sizeof T[0]); i++) {
        drv_error_t e;
        drv_t *d = drv_exact(T[i].text, (int)strlen(T[i].text), &e);
        if (!d != !!T[i].line || (!d && (!e.why || e.line != (T[i].line < 0 ? 0 : T[i].line)))) FAIL("drivers: case %d: line %d, %s", i, e.line, e.why ? e.why : "right");
        free(d);
    }
    drv_error_t e;
    static const char VALVE[] = "model TS0601\nmaker One\nmaker Two \ndp 2 target scale 0.1 write\ndp 13 battery\nhumidity ignore\n";
    drv_t *d = drv_exact(VALVE, sizeof VALVE - 1, &e);
    if (!d || strcmp(d->maker[1], "Two") || d->makers != 2 || d->guess != FIG_THING_THERMOSTAT || d->given != (FIG_THING_TARGET | FIG_THING_BATTERY) || d->write != FIG_THING_TARGET ||
        d->off != FIG_THING_HUMIDITY || d->n != 3 || d->r[0].dp != 2 || d->r[0].type != 2 || d->r[0].scale != 0.1f) FAIL("drivers: a valve isn't read as it's written");
    free(d);
    char n[DRV_NAME];
    if (!drv_name("Tuya  Valve (2).hom", n) || strcmp(n, "tuya-valve-2")) FAIL("drivers: a name: %s", n);
    if (drv_name("....hom", n) || drv_name("", n)) FAIL("drivers: no name is one");
    if (!drv_name("a-name-that-is-longer-than-fits.hom", n) || strlen(n) >= sizeof n) FAIL("drivers: a long name");
}
static void fuzz_drivers(int runs)
{
    static const char *const W[] = { "model", "maker", "kind", "clock", "dp", "attr", "on-join", "write", "scale", "invert", "ignore", "enum", "on", "level", "warmth", "position", "target", "temperature",
                                     "humidity", "power", "energy", "battery", "active", "light", "thermostat", "u8", "s16", "bool", "0", "1", "2", "255", "2000", "0x0201", "0xFFFF", "-1", "0.1", "10000", "99999999999", "#", "\t", "A", "\xC3\xA9" };
    static const char *const L[] = { "maker B", "kind motion", "dp 7 active enum", "dp 3 temperature scale 0.1", "attr 0x0201 1 target write s16", "power scale 0.5", "on-join write 6 0 u8 9", "clock 2000", "# so" };
    int good = 0;
    drv_cases();
    for (int k = 0; k < runs; k++) {
        char b[DRV_TEXT_MAX + 64];
        int n = 0;
        drv_error_t e;
        if (rnd() % 4) n = snprintf(b, sizeof b, "model A%s", rnd() % 8 ? "\n" : " ");
        for (int l = rnd() % 40; l > 0; l--) {
            if (rnd() % 8) n += snprintf(b + n, sizeof b - (size_t)n, "%s", L[rnd() % (sizeof L / sizeof L[0])]);         // (a right one)
            else for (int w = 1 + rnd() % (rnd() % 16 ? 6 : 40); w > 0 && n < (int)sizeof b - 32; w--) n += snprintf(b + n, sizeof b - (size_t)n, "%s ", W[rnd() % (sizeof W / sizeof W[0])]);
            if (n < (int)sizeof b - 32) b[n++] = '\n';
            if (rnd() % 3) break;                              // (short ones mostly: more of them are right)
        }
        for (int m = rnd() % 16 ? 0 : rnd() % 8; m > 0 && n; m--) b[rnd() % (unsigned)n] = (char)rnd();
        if (n && !(rnd() % 8)) n = (int)(rnd() % (unsigned)n);
        drv_t *d = drv_exact(b, n, &e);
        if (!d != !!e.why) FAIL("drivers: run %d: neither right nor wrong", k);
        if (!d) continue;
        good++;
        if (!d->model[0] || d->n > DRV_RULES || d->makers > DRV_MAKERS || d->kind > FIG_THING_SMOKE || d->guess < 0 || d->guess > FIG_THING_OTHER) FAIL("drivers: run %d: out of its limits", k);
        for (int i = 0; i < d->n; i++) if (!(d->r[i].scale >= 0.0001f && d->r[i].scale <= 10000) || d->r[i].from > DRV_JOIN) FAIL("drivers: run %d: rule %d", k, i);
        free(d);
    }
    printf("fuzz: %d drivers' files, %d of them right\n", runs, good);
    if (!good) FAIL("drivers: none was right");
}

// ----- the web's orders, in a server's events -----

const char *fig_err_str(fig_err_t e) { return e ? "error" : "ok"; }
void host_log(char level, const char *tag, const char *fmt, ...) { (void)level; (void)tag; (void)fmt; }

static struct { char id[24]; int what, n; float v; } told;
fig_err_t fig_thing_set(const char *id, int what, float v)
{
    if (strlen(id) >= sizeof told.id && strncmp(id, "long", 4)) FAIL("orders: an id of %zu bytes", strlen(id));
    snprintf(told.id, sizeof told.id, "%s", id);
    told.what = what; told.v = v; told.n++;
    if (what != FIG_THING_ON && what != FIG_THING_LEVEL && what != FIG_THING_WARMTH && what != FIG_THING_POSITION && what != FIG_THING_TARGET) FAIL("orders: what is %d", what);
    if (!(v >= 0 && v <= (what == FIG_THING_TARGET ? 30.0f : 1.0f)) || (what == FIG_THING_ON && v != 0 && v != 1)) FAIL("orders: %d to %f", what, (double)v);
    return FIG_OK;
}
static const char KEY[] = "0123456789abcdef0123456789abcdef";
#define NOW 1798648520LL
/// The events in n bytes, each handed on as link.c does. How many events; *did: the orders carried out.
static int hear(sse_t *s, const char *b, int n, int *did)
{
    int events = 0;
    for (int i = 0; i < n; i++) if (sse_byte(s, b[i])) {
        if (!s->text || strlen(s->event) >= sizeof s->event || (int)strlen(s->text) != s->n || s->n >= SSE_MAX) FAIL("sse: an event of %d bytes", s->n);
        events++;
        const int d = orders_heard(s->event, s->text, KEY, NOW);
        if (d > 0) *did += d;
    }
    return events;
}
static void order_cases(void)
{
#define O(more) "\"k\":\"0123456789abcdef0123456789abcdef\",\"at\":1798648519000,\"i\":\"zb:1\"," more
    static const struct { const char *data; int did; float v; } T[] = {
        { "{\"path\":\"/3\",\"data\":{" O("\"w\":\"on\",\"v\":1") "}}", 1, 1 }, { "{\"path\":\"/3\",\"data\":{" O("\"w\":\"on\",\"v\":1") "}}", 0, 0 },        // (the same again)
        { "{\"path\":\"/f\",\"data\":{" O("\"w\":\"lv\",\"v\":62") "}}", 1, 0.62f }, { "{\"path\":\"/f\",\"data\":{" O("\"w\":\"tg\",\"v\":21.5") "}}", 1, 21.5f },
        { "{\"path\":\"/f\",\"data\":{" O("\"w\":\"tg\",\"v\":4") "}}", 0, 0 }, { "{\"path\":\"/f\",\"data\":{" O("\"w\":\"tg\",\"v\":99") "}}", 0, 0 }, { "{\"path\":\"/f\",\"data\":{" O("\"w\":\"ps\",\"v\":-1") "}}", 0, 0 },
        { "{\"path\":\"/f\",\"data\":{" O("\"w\":\"lv\",\"v\":1e999") "}}", 0, 0 }, { "{\"path\":\"/f\",\"data\":{" O("\"w\":\"lv\",\"v\":null") "}}", 0, 0 }, { "{\"path\":\"/f\",\"data\":{" O("\"w\":\"level\",\"v\":1") "}}", 0, 0 },
        { "{\"path\":\"/f/v\",\"data\":{" O("\"w\":\"on\",\"v\":0") "}}", 0, 0 }, { "{\"path\":\"f\",\"data\":{" O("\"w\":\"on\",\"v\":0") "}}", 0, 0 }, { "{\"path\":\"/\",\"data\":null}", 0, 0 }, { "{\"path\":\"/\"}", 0, 0 },
        { "{\"path\":\"/1\",\"data\":{\"k\":\"0123456789abcdef0123456789abcdeF\",\"at\":1798648519000,\"i\":\"zb:1\",\"w\":\"on\",\"v\":0}}", 0, 0 },
        { "{\"path\":\"/1\",\"data\":{\"k\":\"\",\"at\":1798648519000,\"i\":\"zb:1\",\"w\":\"on\",\"v\":0}}", 0, 0 },
        { "{\"path\":\"/1\",\"data\":{\"k\":\"0123456789abcdef0123456789abcdef\",\"at\":1798648480000,\"i\":\"zb:1\",\"w\":\"on\",\"v\":0}}", 0, 0 },
        { "{\"path\":\"/1\",\"data\":{\"k\":\"0123456789abcdef0123456789abcdef\",\"at\":1798648580000,\"i\":\"zb:1\",\"w\":\"on\",\"v\":0}}", 0, 0 },
        { "{\"path\":\"/1\",\"data\":{\"k\":\"0123456789abcdef0123456789abcdef\",\"at\":1e30,\"i\":\"zb:1\",\"w\":\"on\",\"v\":0}}", 0, 0 },
        // two at once, the later first, and one of them in a list
        { "{\"path\":\"/\",\"data\":{\"1\":{" O("\"w\":\"wm\",\"v\":10") "},\"0\":{\"k\":\"0123456789abcdef0123456789abcdef\",\"at\":1798648518000,\"i\":\"zb:1\",\"w\":\"wm\",\"v\":90}}}", 2, 0.1f },
        { "{\"path\":\"/\",\"data\":[null,{" O("\"w\":\"ps\",\"v\":50") "},7,[],\"x\"]}", 1, 0.5f },
        // the key is over: nothing in it is done, not even an order that is right
        { "{\"path\":\"/void\",\"data\":\"0123456789abcdef0123456789abcdef\"}", ORDERS_VOID, 0 }, { "{\"path\":\"/void\",\"data\":\"0123456789abcdef0123456789abcdee\"}", 0, 0 }, { "{\"path\":\"/void\",\"data\":{}}", 0, 0 },
        { "{\"path\":\"/\",\"data\":{\"5\":{" O("\"w\":\"lv\",\"v\":33") "},\"void\":\"0123456789abcdef0123456789abcdef\"}}", ORDERS_VOID, 0 }, { "{\"path\":\"/5\",\"data\":\"0123456789abcdef0123456789abcdef\"}", 0, 0 },
        { "{\"path\":\"/\",\"data\":{\"5\":{" O("\"w\":\"lv\",\"v\":33") "},\"void\":\"x\"}}", 1, 0.33f },
        { "[[[[[[[[[[]]]]]]]]]]", 0, 0 }, { "{\"path\":\"/1\",\"data\":[[[[1]]]]}", 0, 0 }, { "", 0, 0 }, { "null", 0, 0 }, { "\"\\", 0, 0 },
    };
    orders_forget();
    for (int i = 0; i < (int)(sizeof T / sizeof T[0]); i++) {
        const int d = orders_heard("put", T[i].data, KEY, NOW);
        if (d != T[i].did || (d > 0 && !(told.v > T[i].v - 1e-4f && told.v < T[i].v + 1e-4f))) FAIL("orders: case %d: %d done, to %g", i, d, (double)told.v);
    }
    orders_forget();
    if (orders_heard("put", T[0].data, KEY, 0) || orders_heard("keep-alive", T[0].data, KEY, NOW) || orders_heard("put", T[0].data, "", NOW)) FAIL("orders: done with no clock, of another event or with no key");
    // the reader: a name, data in two lines, what isn't an event, one too long and the one after it
    sse_t s = { 0 };
    int did = 0;
    static const char A[] = "event: put\r\ndata: {\"path\":\ndata:\"/\"}\n\n: a word\nid: 7\n\ndata\n\nevent: a-name-that-is-too-long\ndata: x\n\n";
    const int cut = (int)(strstr(A, ": a word") - A);
    if (hear(&s, A, cut, &did) != 1 || strcmp(s.event, "put") || strcmp(s.text, "{\"path\":\n\"/\"}")) FAIL("sse: \"%s\" \"%s\"", s.event, s.text ? s.text : "");
    if (hear(&s, A + cut, (int)sizeof A - 1 - cut, &did) != 1 || strcmp(s.event, "a-name-that-is-") || strcmp(s.text, "x")) FAIL("sse: \"%s\" \"%s\"", s.event, s.text ? s.text : "");
    char *const big = malloc(3 * SSE_MAX);
    int n = snprintf(big, 32, "event: put\ndata: ");
    memset(big + n, 'a', 2 * SSE_MAX); n += 2 * SSE_MAX;
    n += snprintf(big + n, 64, "\ndata: b\n\nevent: put\ndata: c\n\n");
    if (hear(&s, big, n, &did) != 1 || strcmp(s.text, "c")) FAIL("sse: after one too long: \"%s\"", s.text ? s.text : "");
    free(big);
    sse_free(&s);
    if (did) FAIL("sse: %d orders in none", did);
}
static void fuzz_orders(int runs)
{
    static const char *const W[] = { "event: put\n", "event: patch\n", "data: ", "data:", "\n", "\n\n", "{", "}", "[", "]", ",", ":", "\"", "\"path\":", "\"/\"", "\"/3\"", "\"data\":", "null", "\"i\":\"zb:1\"", "\"w\":\"on\"", "\"w\":\"lv\"", "\"w\":\"tg\"",
                                     "\"v\":1", "\"v\":-7", "\"v\":\"1\"", "\"v\":1e400", "\"k\":\"0123456789abcdef0123456789abcdef\"", "\"k\":\"x\"", "\"at\":1798648519000", "\"at\":-1", "\\", "\\u0000", "\xC3",
                                     "\"/void\"", "\"void\":", "\"0123456789abcdef0123456789abcdef\"" };
    int events = 0, did = 0;
    sse_t s = { 0 };
    order_cases();
    for (int k = 0; k < runs; k++) {
        char b[6000];
        int n = 0;
        if (rnd() % 3) {                                       // (nearly a right one: some fields, in any order, one of them another's)
            n = snprintf(b, sizeof b, "event: put\ndata: {\"path\":\"%s\",\"data\":%s", rnd() % 2 ? "/" : "/3", rnd() % 2 ? "{\"3\":{" : "{");
            for (int i = 0; i < 5; i++) n += snprintf(b + n, sizeof b - (size_t)n, "%s%s", i ? "," : "", rnd() % 12 ? ((const char *const[]){ "\"i\":\"zb:1\"", rnd() % 2 ? "\"w\":\"on\"" : "\"w\":\"lv\"", "\"v\":1", W[26], "\"at\":1798648519000" })[i] : W[rnd() % (sizeof W / sizeof W[0])]);
            n += snprintf(b + n, sizeof b - (size_t)n, "%s\n\n", rnd() % 2 ? "}}}" : "}}");
            for (int m = rnd() % 8 ? 0 : rnd() % 4; m > 0; m--) b[rnd() % (unsigned)n] = (char)rnd();
        } else for (int w = rnd() % (rnd() % 16 ? 30 : 600); w > 0 && n < (int)sizeof b - 64; w--) n += snprintf(b + n, sizeof b - (size_t)n, "%s", W[rnd() % (sizeof W / sizeof W[0])]);
        orders_forget();
        events += hear(&s, b, n, &did);
        if (!(rnd() % 64)) sse_free(&s);                       // (the connection ended there)
    }
    sse_free(&s);
    printf("fuzz: %d events, %d orders carried out\n", events, did);
    if (!events || !did) FAIL("orders: none was right");
}

int main(int argc, char **argv)
{
    int n = argc > 1 ? atoi(argv[1]) : 20000;
    rng = argc > 2 ? strtoull(argv[2], NULL, 0) : 0x9E3779B97F4A7C15ull;
    fuzz_cdinfo(n * 5);
    fuzz_store(n / 10);
    fuzz_drivers(n * 5);
    fuzz_orders(n * 5);
    printf("fuzz: %s\n", fails ? "FAILED" : "PASS");
    return fails ? 1 : 0;
}
