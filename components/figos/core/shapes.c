// Fast antialiased shapes as spans (see shapes.h for the method). gfx.c's shape functions call these.
#include "fig_os.h"
#include "shapes.h"
#include "dl.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifdef ESP_PLATFORM
#include "esp_attr.h"
#define FAST_DATA DRAM_ATTR   // the few small tables read per edge pixel: internal RAM, not flash
#else
#define FAST_DATA
#endif

// ----- tables -----

// g(z) = 2 / (1 + √(1 + z)) in 1/32768, z from −0.75 in steps of 1/64 (258 entries, 516 bytes). With E = d² − r² and
// w = E / 2r, the distance to the rim is d − r = w · g(E / r²) exactly; the table interpolated is good to ~1e-5.
static const FAST_DATA uint16_t gtab[258] = {
    43691, 43247, 42825, 42422, 42037, 41668, 41314, 40973, 40646, 40330, 40025, 39730, 39445, 39169, 38902, 38642,
    38390, 38145, 37907, 37675, 37449, 37229, 37014, 36805, 36601, 36401, 36206, 36015, 35829, 35646, 35467, 35292,
    35121, 34953, 34788, 34626, 34467, 34312, 34159, 34009, 33861, 33717, 33574, 33434, 33297, 33161, 33028, 32897,
    32768, 32641, 32516, 32393, 32271, 32152, 32034, 31918, 31803, 31691, 31579, 31469, 31361, 31254, 31149, 31045,
    30942, 30840, 30740, 30641, 30544, 30447, 30352, 30258, 30165, 30073, 29982, 29892, 29803, 29715, 29629, 29543,
    29458, 29374, 29291, 29208, 29127, 29047, 28967, 28888, 28810, 28733, 28656, 28581, 28506, 28432, 28358, 28285,
    28213, 28142, 28071, 28001, 27932, 27863, 27795, 27727, 27660, 27594, 27528, 27463, 27399, 27335, 27271, 27208,
    27146, 27084, 27023, 26962, 26902, 26842, 26782, 26724, 26665, 26607, 26550, 26493, 26436, 26380, 26324, 26269,
    26214, 26160, 26106, 26052, 25999, 25946, 25894, 25842, 25790, 25739, 25688, 25638, 25588, 25538, 25488, 25439,
    25390, 25342, 25294, 25246, 25199, 25151, 25105, 25058, 25012, 24966, 24921, 24875, 24830, 24786, 24741, 24697,
    24653, 24610, 24566, 24523, 24481, 24438, 24396, 24354, 24312, 24271, 24230, 24189, 24148, 24108, 24068, 24028,
    23988, 23948, 23909, 23870, 23831, 23793, 23754, 23716, 23678, 23641, 23603, 23566, 23529, 23492, 23455, 23419,
    23383, 23346, 23311, 23275, 23239, 23204, 23169, 23134, 23100, 23065, 23031, 22996, 22962, 22929, 22895, 22862,
    22828, 22795, 22762, 22729, 22697, 22664, 22632, 22600, 22568, 22536, 22504, 22473, 22442, 22410, 22379, 22349,
    22318, 22287, 22257, 22226, 22196, 22166, 22136, 22107, 22077, 22048, 22018, 21989, 21960, 21931, 21902, 21874,
    21845, 21817, 21789, 21761, 21733, 21705, 21677, 21649, 21622, 21594, 21567, 21540, 21513, 21486, 21459, 21433,
    21406, 21380,
};

// The round panel: the first pixel of rows 0…232 that the disc of radius 233 round (233, 233) touches (the rest by
// symmetry: row 465 − y, and x1 = 466 − x0).
#if FIG_GLASS_CORNER                     // a square glass: every row shows whole (its corners round off by themselves)
#define ROUND_IN(y) ((void)(y), 0)
#elif FIG_W == 466 && FIG_H == 466
#define ROUND_IN(y) round_in[(y) < 233 ? (y) : FIG_H - 1 - (y)]
static const uint8_t round_in[233] = {
    211, 202, 195, 190, 184, 180, 176, 172, 168, 165, 162, 159, 156, 153, 150, 148, 145, 143, 140, 138,
    136, 134, 132, 130, 128, 126, 124, 122, 120, 118, 116, 115, 113, 111, 110, 108, 107, 105, 103, 102,
    100, 99, 98, 96, 95, 94, 92, 91, 90, 88, 87, 86, 85, 83, 82, 81, 80, 79, 78, 76,
    75, 74, 73, 72, 71, 70, 69, 68, 67, 66, 65, 64, 63, 62, 61, 60, 59, 59, 58, 57,
    56, 55, 54, 53, 53, 52, 51, 50, 49, 49, 48, 47, 46, 46, 45, 44, 43, 43, 42, 41,
    40, 40, 39, 38, 38, 37, 37, 36, 35, 35, 34, 33, 33, 32, 32, 31, 30, 30, 29, 29,
    28, 28, 27, 27, 26, 26, 25, 25, 24, 24, 23, 23, 22, 22, 21, 21, 20, 20, 19, 19,
    18, 18, 18, 17, 17, 16, 16, 16, 15, 15, 14, 14, 14, 13, 13, 13, 12, 12, 12, 11,
    11, 11, 10, 10, 10, 9, 9, 9, 8, 8, 8, 8, 7, 7, 7, 7, 6, 6, 6, 6,
    5, 5, 5, 5, 4, 4, 4, 4, 4, 4, 3, 3, 3, 3, 3, 2, 2, 2, 2, 2,
    2, 2, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
};
#else
// another panel (multi-size.md): the same rule, floor(R − √(R² − (R − (y + 1))²)) with R = FIG_W / 2, made once
static uint8_t round_tab[FIG_H / 2 + 1];
static bool round_made;
static const uint8_t *round_in_tab(void)
{
    if (!round_made) {
        const float R = FIG_W / 2.0f;
        for (int y = 0; y <= FIG_H / 2; y++) { float d = R - (y + 1), q = R * R - d * d; round_tab[y] = (uint8_t)floorf(R - sqrtf(q > 0 ? q : 0)); }
        round_made = true;
    }
    return round_tab;
}
#define ROUND_IN(y) round_in_tab()[(y) < FIG_H / 2 ? (y) : FIG_H - 1 - (y)]
#endif

void shape_round_inset(int y, int *x0, int *x1)
{
    if ((unsigned)y >= FIG_H) { *x0 = *x1 = 0; return; }
    int i = ROUND_IN(y);
    *x0 = i; *x1 = FIG_W - i;
}

// ----- the frame's hash (gfx.h): every entry point hashes what it was asked to draw; in a probe it draws nothing -----

#if GFX_BANDS
#define PROBE(tag, ...) ((void)0)        // (a list of operations is compared instead: dl.h)
#define PROBE_XY(tag, xy, n, ...) ((void)0)
#else
#define PROBE(tag, ...) do { const float pv_[] = { __VA_ARGS__ }; gfx_hash_f(100 + (tag), pv_, (int)(sizeof pv_ / sizeof pv_[0])); \
                             if (gfx_probing()) return; } while (0)
#define PROBE_XY(tag, xy, n, ...) do { const float pv_[] = { __VA_ARGS__ }; gfx_hash_f(100 + (tag), pv_, (int)(sizeof pv_ / sizeof pv_[0])); \
                                       gfx_hash_f(150, (xy), 2 * ((n) > 0 ? (n) : 0)); if (gfx_probing()) return; } while (0)
#endif
#define COLF(c, a) (c).r, (c).g, (c).b, (a)
#define COLC(c) (float)(c).r, (float)(c).g, (float)(c).b, (float)(c).a

// ----- drawing state -----

#define MAXIV 64   // spans a row of a stroke may write before they're merged

typedef struct {
    uint8_t r, g, b, a8;
    uint32_t aq;            // alpha × 255 × 256 (0…65280): edges multiply coverage by this before rounding once
} paint_t;

typedef struct {
    uint8_t *fb;
#if GFX_BANDS
    int stride;             // bytes a row of the band (fb is biased to pixel (0, 0): dl.h)
#endif
    int cx0, cy0, cx1, cy1; // clip, [x0, x1) × [y0, y1)
    bool round, touch;
    const int16_t *rx0, *rx1; // shape_clip_rows: each row's own [x0, x1), rows ry0…ry1 (NULL: off)
    int ry0, ry1;
    int bx0, by0, bx1, by1; // what the current shape drew
    uint32_t px;            // pixels written (for the benchmark)
    int niv;
    int16_t iv[MAXIV][2];   // a stroke row's spans in abuf
    uint8_t abuf[FIG_W];    // a stroke or polygon row's alpha (always zero between rows)
} ctx_t;

static ctx_t dctx = { .cx0 = 0, .cy0 = 0, .cx1 = FIG_W, .cy1 = FIG_H, .round = false, .touch = true };

#if GFX_BANDS
static ctx_t *begin(void)   // a recorded operation running again: into its band, inside its clip
{
    ctx_t *c = &dctx;
    c->fb = dl_tgt.fb; c->stride = dl_tgt.stride;
    c->cx0 = dl_tgt.x0; c->cy0 = dl_tgt.y0; c->cx1 = dl_tgt.x1; c->cy1 = dl_tgt.y1;
    const dl_clip_t *k = dl_tgt.clip;
    c->round = k->round; c->rx0 = k->rx0; c->rx1 = k->rx1; c->ry0 = k->ry0; c->ry1 = k->ry1;
    return c;
}
static void end(ctx_t *c) { (void)c; }

// what's asked for while recording: kept here, and copied with each operation (dl_add)
static int rq_x0, rq_y0, rq_x1 = FIG_W, rq_y1 = FIG_H;
static bool rq_round;
static const int16_t *rq_rx0, *rq_rx1;
static int rq_ry0, rq_ry1;
void shape__clip_now(dl_clip_t *k)
{
    int x0 = rq_x0, y0 = rq_y0, x1 = rq_x1, y1 = rq_y1, f0, g0, f1, g1;
    if (gfx__frame_clip_px(&f0, &g0, &f1, &g1)) {
        if (x0 < f0) x0 = f0;
        if (y0 < g0) y0 = g0;
        if (x1 > f1) x1 = f1;
        if (y1 > g1) y1 = g1;
    }
    k->x0 = (int16_t)x0; k->y0 = (int16_t)y0; k->x1 = (int16_t)x1; k->y1 = (int16_t)y1;
    k->round = rq_round;
    if (rq_rx0) { k->rx0 = rq_rx0; k->rx1 = rq_rx1; k->ry0 = (int16_t)rq_ry0; k->ry1 = (int16_t)rq_ry1; }
}
void shape__clip_apply(void) { }
static void clip_px(int x0, int y0, int x1, int y1)
{
    rq_x0 = x0 < 0 ? 0 : x0; rq_y0 = y0 < 0 ? 0 : y0;
    rq_x1 = x1 > FIG_W ? FIG_W : x1; rq_y1 = y1 > FIG_H ? FIG_H : y1;
}
void shape_clip(int x0, int y0, int x1, int y1)   // (reference px)
{
    clip_px((int)floorf(gfx_px(x0)), (int)floorf(gfx_px(y0)), (int)ceilf(gfx_px(x1)), (int)ceilf(gfx_px(y1)));
}
void shape_clip_round(bool on) { rq_round = on; }
void shape_clip_reset(void) { clip_px(0, 0, FIG_W, FIG_H); rq_round = false; rq_rx0 = rq_rx1 = NULL; }
void shape_clip_rows(const int16_t *x0, const int16_t *x1, int y0, int y1) { rq_rx0 = x0; rq_rx1 = x1; rq_ry0 = y0; rq_ry1 = y1; }
#else
static ctx_t *begin(void)
{
    ctx_t *c = &dctx;
    c->fb = gfx_rgb();
    c->bx0 = c->by0 = 1 << 20;
    c->bx1 = c->by1 = -(1 << 20);
    return c;
}

static void end(ctx_t *c)
{
    if (c->touch && c->bx0 < c->bx1) gfx_touch(c->bx0, c->by0, c->bx1, c->by1);
}

static int rq_x0, rq_y0, rq_x1 = FIG_W, rq_y1 = FIG_H;   // the clip asked for (shape_clip), before the frame clip
void shape__clip_apply(void)
{
    int x0 = rq_x0, y0 = rq_y0, x1 = rq_x1, y1 = rq_y1, f0, g0, f1, g1;
    if (gfx__frame_clip_px(&f0, &g0, &f1, &g1)) {        // a retained frame's (gfx.h): inside it too
        if (x0 < f0) x0 = f0;
        if (y0 < g0) y0 = g0;
        if (x1 > f1) x1 = f1;
        if (y1 > g1) y1 = g1;
    }
    dctx.cx0 = x0; dctx.cy0 = y0; dctx.cx1 = x1; dctx.cy1 = y1;
}
static void clip_px(int x0, int y0, int x1, int y1)
{
    rq_x0 = x0 < 0 ? 0 : x0; rq_y0 = y0 < 0 ? 0 : y0;
    rq_x1 = x1 > FIG_W ? FIG_W : x1; rq_y1 = y1 > FIG_H ? FIG_H : y1;
    shape__clip_apply();
}
void shape_clip(int x0, int y0, int x1, int y1)   // (reference px)
{
    { const float v[4] = { (float)x0, (float)y0, (float)x1, (float)y1 }; gfx_hash_f(90, v, 4); }
#if GFX_SCALED
    x0 = (int)floorf(gfx_px(x0)); y0 = (int)floorf(gfx_px(y0)); x1 = (int)ceilf(gfx_px(x1)); y1 = (int)ceilf(gfx_px(y1));
#endif
    clip_px(x0, y0, x1, y1);
}
void shape_clip_round(bool on) { const float v = on; gfx_hash_f(91, &v, 1); dctx.round = on; }
void shape_clip_reset(void)
{
    const float v = 1; gfx_hash_f(93, &v, 1);
    { const float w[4] = { 0, 0, FIG_W, FIG_H }; gfx_hash_f(90, w, 4); }   // (as shape_clip(0, 0, FIG_W, FIG_H) hashed it)
    clip_px(0, 0, FIG_W, FIG_H); dctx.round = false; dctx.rx0 = dctx.rx1 = NULL;
}
void shape_clip_rows(const int16_t *x0, const int16_t *x1, int y0, int y1)
{
    { const float v[2] = { (float)y0, (float)y1 }; gfx_hash_f(92, v, 2); }
    if (x0 && x1 && y1 > y0) { gfx_hash_bytes(x0 + y0, (size_t)(y1 - y0) * 2); gfx_hash_bytes(x1 + y0, (size_t)(y1 - y0) * 2); }
    dctx.rx0 = x0; dctx.rx1 = x1; dctx.ry0 = y0; dctx.ry1 = y1;
}
#endif

static paint_t paint_f(fig_color_t c, float a)
{
    paint_t p = { shape_u8(c.r), shape_u8(c.g), shape_u8(c.b), shape_u8(a), 0 };
    float q = a * 65280.0f + 0.5f;
    p.aq = a <= 0 ? 0 : a >= 1 ? 65280 : (uint32_t)q;
    return p;
}

static paint_t paint_c(shape_col c) { return (paint_t){ c.r, c.g, c.b, c.a, (uint32_t)c.a << 8 }; }

// coverage (0…4096) × the paint's alpha → an 8-bit alpha, rounded once
static inline uint32_t alpha_of(const paint_t *p, uint32_t cov) { return (cov * p->aq + (1u << 19)) >> 20; }

// floor/ceil for floats in pixel range (clamped well past the screen), without libm calls
static inline int ifloor(float v)
{
    if (!(v > -1e6f)) v = -1e6f;
    if (v > 1e6f) v = 1e6f;
    int i = (int)v;
    return i - (v < (float)i);
}
static inline int iceil(float v)
{
    if (!(v > -1e6f)) v = -1e6f;
    if (v > 1e6f) v = 1e6f;
    int i = (int)v;
    return i + (v > (float)i);
}

static inline bool okf(float v) { return isfinite(v); }

// √x for a row's extent, without libm's sqrtf or a divide: the bit-trick reciprocal square root and three Newton
// steps (relative error ~1e-7, a few 1e-5 px across the screen)
static inline float fsqrt(float x)
{
    if (!(x > 0)) return 0;
    union { float f; uint32_t i; } u = { x };
    u.i = 0x5f375a86u - (u.i >> 1);
    float y = u.f, hx = 0.5f * x;
    y *= 1.5f - hx * y * y;
    y *= 1.5f - hx * y * y;
    y *= 1.5f - hx * y * y;
    return x * y;
}

// a row's span [x0, x1) clipped; false when nothing is left
static inline bool clipx(const ctx_t *c, int y, int *x0, int *x1)
{
    int a = *x0 > c->cx0 ? *x0 : c->cx0, b = *x1 < c->cx1 ? *x1 : c->cx1;
    if (c->round) {
        int i = ROUND_IN(y);
        if (a < i) a = i;
        if (b > FIG_W - i) b = FIG_W - i;
    }
    if (c->rx0) {
        if (y < c->ry0 || y >= c->ry1) return false;
        if (a < c->rx0[y - c->ry0]) a = c->rx0[y - c->ry0];
        if (b > c->rx1[y - c->ry0]) b = c->rx1[y - c->ry0];
    }
    *x0 = a; *x1 = b;
    return a < b;
}

static inline void mark(ctx_t *c, int y, int x0, int x1)
{
#if GFX_BANDS                            // (what a shape touches is known from its operation's box)
    (void)c; (void)y; (void)x0; (void)x1;
    return;
#endif
    if (x0 < c->bx0) c->bx0 = x0;
    if (x1 > c->bx1) c->bx1 = x1;
    if (y < c->by0) c->by0 = y;
    if (y + 1 > c->by1) c->by1 = y + 1;
    c->px += x1 - x0;
}

#if GFX_BANDS
static inline uint8_t *at(const ctx_t *c, int x, int y) { return c->fb + y * c->stride + x * 3; }
#else
static inline uint8_t *at(const ctx_t *c, int x, int y) { return c->fb + (y * FIG_W + x) * 3; }
#endif

// ----- spans -----

// n pixels of one colour: a store, 12 bytes (4 pixels) as three 32-bit words once aligned
static void fill_rgb(uint8_t *p, int n, uint8_t r, uint8_t g, uint8_t b)
{
    const uint8_t col[3] = { r, g, b };
    int bytes = 3 * n, ph = 0;
    while (((uintptr_t)p & 3) && bytes) { *p++ = col[ph]; ph = ph == 2 ? 0 : ph + 1; bytes--; }
    if (bytes >= 12) {
        uint8_t pat[12];
        for (int i = 0, k = ph; i < 12; i++, k = k == 2 ? 0 : k + 1) pat[i] = col[k];
        uint32_t w0, w1, w2;
        memcpy(&w0, pat, 4); memcpy(&w1, pat + 4, 4); memcpy(&w2, pat + 8, 4);
        uint32_t *q = (uint32_t *)(void *)p;
        int k = bytes / 12;
        for (int i = 0; i < k; i++, q += 3) { q[0] = w0; q[1] = w1; q[2] = w2; }
        p = (uint8_t *)q;
        bytes -= 12 * k;
    }
    while (bytes--) { *p++ = col[ph]; ph = ph == 2 ? 0 : ph + 1; }
}

// n pixels with one colour over them at alpha a (0 < a < 255)
static void blend_run(uint8_t *p, int n, uint32_t r, uint32_t g, uint32_t b, uint32_t a)
{
    uint32_t k = 255 - a, ra = r * a, ga = g * a, ba = b * a;
#if GFX_BANDS
    // four pixels are three words, two bytes of a word in one multiply: the same bytes as below, in under half the time;
    // and what lies under a translucent shape is mostly flat, so four pixels like the last four get the last answer
    if (n >= 8) {
        while ((uintptr_t)p & 3) {
            p[0] = shape_div255(ra + p[0] * k); p[1] = shape_div255(ga + p[1] * k); p[2] = shape_div255(ba + p[2] * k);
            p += 3; n--;
        }
        const uint32_t H = 0x00FF00FF, R5 = 0x00800080;
        const uint32_t e0 = (ra | ba << 16) + R5, o0 = (ga | ra << 16) + R5, e1 = (ga | ra << 16) + R5, o1 = (ba | ga << 16) + R5,
                       e2 = (ba | ga << 16) + R5, o2 = (ra | ba << 16) + R5;
        uint32_t *w = (uint32_t *)(void *)p, i0 = 0, i1 = 0, i2 = 0, r0 = 0, r1 = 0, r2 = 0;
        bool have = false;
        for (; n >= 4; n -= 4, w += 3) {
            const uint32_t v0 = w[0], v1 = w[1], v2 = w[2];
            if (!have || ((v0 ^ i0) | (v1 ^ i1) | (v2 ^ i2))) {
                #define LANES(v, e, o, out) do { \
                    uint32_t A_ = ((v) & H) * k + (e), B_ = (((v) >> 8) & H) * k + (o); \
                    A_ += (A_ >> 8) & H; B_ += (B_ >> 8) & H; \
                    out = ((A_ >> 8) & H) | (B_ & ~H); } while (0)
                LANES(v0, e0, o0, r0); LANES(v1, e1, o1, r1); LANES(v2, e2, o2, r2);
                #undef LANES
                i0 = v0; i1 = v1; i2 = v2; have = true;
            }
            w[0] = r0; w[1] = r1; w[2] = r2;
        }
        p = (uint8_t *)w;
    }
#endif
    for (int i = 0; i < n; i++, p += 3) {
        p[0] = shape_div255(ra + p[0] * k);
        p[1] = shape_div255(ga + p[1] * k);
        p[2] = shape_div255(ba + p[2] * k);
    }
}

#if GFX_BANDS
// a block of one colour, n pixels wide: the words worked out once for all its rows (a band's rows are few, and working
// them out costs more than storing them)
static void fill_block(uint8_t *p, int stride, int rows, int n, uint8_t r, uint8_t g, uint8_t b)
{
    int head = (int)(-(uintptr_t)p & 3), k = (3 * n - head) / 12, tail = 3 * n - head - 12 * k;
    if ((stride & 3) || k <= 0) {
        for (; rows > 0; rows--, p += stride) fill_rgb(p, n, r, g, b);
        return;
    }
    const uint8_t col[3] = { r, g, b };
    uint8_t pat[12];
    for (int i = 0; i < 12; i++) pat[i] = col[(i + head) % 3];
    uint32_t w0, w1, w2;
    memcpy(&w0, pat, 4); memcpy(&w1, pat + 4, 4); memcpy(&w2, pat + 8, 4);
    for (; rows > 0; rows--, p += stride) {
        for (int i = 0; i < head; i++) p[i] = col[i];
        uint32_t *q = (uint32_t *)(void *)(p + head);
        for (int i = k; i; i--, q += 3) { q[0] = w0; q[1] = w1; q[2] = w2; }
        uint8_t *t = (uint8_t *)q;
        for (int i = 0; i < tail; i++) t[i] = pat[i];
    }
}
#endif

// [x0, x1) of row y at alpha a (already clipped and marked)
static inline void run_a(ctx_t *c, int y, int x0, int x1, const paint_t *p, uint32_t a)
{
    if (a >= 255) fill_rgb(at(c, x0, y), x1 - x0, p->r, p->g, p->b);
    else if (a) blend_run(at(c, x0, y), x1 - x0, p->r, p->g, p->b, a);
}

// a span at a coverage that's the same all along it (4096 = inside)
static void span_cov(ctx_t *c, int y, int x0, int x1, const paint_t *p, uint32_t cov)
{
    if (!clipx(c, y, &x0, &x1)) return;
    uint32_t a = cov >= 4096 ? p->a8 : alpha_of(p, cov);
    if (!a) return;
    mark(c, y, x0, x1);
    run_a(c, y, x0, x1, p, a);
}

#if GFX_BANDS
/// span_cov on rows y0…y1 − 1, where no clip is a row's own (c->round, c->rx0).
static void block_cov(ctx_t *c, int y0, int y1, int x0, int x1, const paint_t *p, uint32_t cov)
{
    if (x0 < c->cx0) x0 = c->cx0;
    if (x1 > c->cx1) x1 = c->cx1;
    if (x0 >= x1) return;
    const uint32_t a = cov >= 4096 ? p->a8 : alpha_of(p, cov);
    if (a >= 255) fill_block(at(c, x0, y0), c->stride, y1 - y0, x1 - x0, p->r, p->g, p->b);
    else if (a) for (int y = y0; y < y1; y++) blend_run(at(c, x0, y), x1 - x0, p->r, p->g, p->b, a);
}
#endif

#if !GFX_BANDS                          // (nothing in the OS draws a lone span)
void shape_span(int y, int x0, int x1, shape_col col)
{
    if ((unsigned)y >= FIG_H || !col.a) return;
    PROBE(20, y, x0, x1, COLC(col));
    ctx_t *c = begin();
    paint_t p = paint_c(col);
    if (y >= c->cy0 && y < c->cy1 && clipx(c, y, &x0, &x1)) { mark(c, y, x0, x1); run_a(c, y, x0, x1, &p, p.a8); }
    end(c);
}

void shape_span_over(int y, int x0, int x1, uint8_t pr, uint8_t pg, uint8_t pb, uint8_t a)
{
    if ((unsigned)y >= FIG_H) return;
    PROBE(21, y, x0, x1, pr, pg, pb, a);
    ctx_t *c = begin();
    if (y >= c->cy0 && y < c->cy1 && clipx(c, y, &x0, &x1)) {
        mark(c, y, x0, x1);
        uint8_t *q = at(c, x0, y);
        if (a >= 255) fill_rgb(q, x1 - x0, pr, pg, pb);
        else for (int i = x0; i < x1; i++, q += 3) shape_over_px(q, pr, pg, pb, a);
    }
    end(c);
}
#endif

// ----- circles: E = sx·dx² + sy·dy² − m² (a circle: sx = sy = 1, m = r; an ellipse: m = min(rx, ry), sx = (m/rx)²)
// is d² − m² for the circle of radius m that the ellipse's coverage is measured against. The rim's coverage is
// ½ − (d − m), clamped. -----

typedef struct {
    float m, sx, sy, isx;   // isx = 1 / sx
    float O, I;             // E + m² below O: some coverage; at most I: inside
    int32_t K;              // 2³⁰ / m (m ≥ 1)
    int32_t mq, m2q;        // m in 16.16, m² in E's fixed point (m < 1: exact square root instead of the table)
    int sh;                 // E carries 16 + sh fraction bits (as many as its range on the rim leaves room for)
    float one;              // 2^(16 + sh)
    bool small, exact;      // exact: sx = 1, so stepping E along a row is exact
} circ_t;

static void circ_init(circ_t *k, float rx, float ry)
{
    float m = rx < ry ? rx : ry;
    k->m = m;
    k->exact = rx == ry;
    k->sx = k->exact ? 1 : (m / rx) * (m / rx);
    k->sy = k->exact ? 1 : (m / ry) * (m / ry);
    k->isx = k->exact ? 1 : (rx / m) * (rx / m);
    k->O = (m + 0.5f) * (m + 0.5f);
    k->I = m > 0.5f ? (m - 0.5f) * (m - 0.5f) : -1;
    k->small = !(m >= 1);
    k->K = k->small ? 0 : (int32_t)(1073741824.0f / m);
    // on the rim |E| ≤ m + ¼ and its step |dE| ≤ 2m + 2 (an ellipse's are scaled to its m too): keep
    // (m + 2) · 2^(16 + sh) under 2²⁹, so both fit in 32 bits with room to spare
    int sh = 8;
    while (sh > 0 && (m + 2) * (float)(1 << (16 + sh)) >= 536870912.0f) sh--;
    k->sh = sh;
    k->one = (float)(1 << (16 + sh));
    k->mq = (int32_t)(m * 65536);
    k->m2q = (int32_t)(m * m * k->one + 0.5f);
}

// The pixels of row py the circle round (cx, cy) covers at all, [*s0, *s1], and fully, [*f0, *f1] (empty: f0 > f1).
static bool circ_row(const circ_t *k, float cx, float cy, float py, int *s0, int *s1, int *f0, int *f1)
{
    float dy = py - cy, e = k->sy * dy * dy, rem = k->O - e;
    if (!(rem > 0)) return false;
    float h = fsqrt(rem * k->isx);
    *s0 = ifloor(cx - h - 0.5f) + 1;
    *s1 = iceil(cx + h - 0.5f) - 1;
    if (*s0 > *s1) return false;
    float ri = k->I - e;
    if (ri >= 0) {
        float hi = fsqrt(ri * k->isx);
        *f0 = iceil(cx - hi - 0.5f);
        *f1 = ifloor(cx + hi - 0.5f);
        if (*f0 < *s0) *f0 = *s0;
        if (*f1 > *s1) *f1 = *s1;
    } else { *f0 = *s1 + 1; *f1 = *s1; }
    return true;
}

static inline uint32_t isqrt32(uint32_t v)
{
    uint32_t r = 0, b = 1u << 30;
    while (b > v) b >>= 2;
    while (b) {
        if (v >= r + b) { v -= r + b; r = (r >> 1) + b; }
        else r >>= 1;
        b >>= 2;
    }
    return r;
}

// coverage 0…4096 from E (16.16 px²)
static inline uint32_t cov_of(const circ_t *k, int32_t E)
{
    int32_t d;   // d − m, 16.16 px
    if (!k->small) {
        int32_t w = (int32_t)(((int64_t)(E >> k->sh) * k->K) >> 31); // E / 2m (16.16 is plenty here)
        if (w > 131072) w = 131072;
        else if (w < -131072) w = -131072;
        int32_t z = (int32_t)(((int64_t)w * k->K) >> 29) + 49152;   // E / m², from −0.75
        if (z < 0) z = 0;
        else if (z > 262143) z = 262143;
        int i = z >> 10, f = z & 1023;
        int32_t g = gtab[i] + (((gtab[i + 1] - gtab[i]) * f) >> 10);
        d = ((w >> 2) * g) >> 13;
    } else {
        int32_t d2 = E + k->m2q;                                    // d², 16 + sh fraction bits (sh = 8 here)
        if (d2 < 0) d2 = 0;
        else if (d2 > (4 << 24) - 1) d2 = (4 << 24) - 1;
        d = (int32_t)(isqrt32((uint32_t)d2 << (12 - k->sh)) << 2) - k->mq;
    }
    int32_t v = (32768 - d + 8) >> 4;
    return v < 0 ? 0 : v > 4096 ? 4096 : (uint32_t)v;
}

typedef struct { int32_t E, dE, dd; } cit_t;

static inline int32_t fxs(float v)   // v already scaled
{
    if (v > 2.0e9f) v = 2.0e9f;
    if (v < -2.0e9f) v = -2.0e9f;
    return (int32_t)(v + (v >= 0 ? 0.5f : -0.5f));
}

static inline int32_t fx16(float v)
{
    v *= 65536.0f;
    if (v > 2.0e9f) v = 2.0e9f;
    if (v < -2.0e9f) v = -2.0e9f;
    return (int32_t)(v + (v >= 0 ? 0.5f : -0.5f));
}

// E at pixel x of row py, and its steps along the row
static inline void cit_start(const circ_t *k, cit_t *it, float cx, float cy, float py, int x)
{
    float dx = x + 0.5f - cx, dy = py - cy;
    it->E = fxs((k->sx * dx * dx + k->sy * dy * dy - k->m * k->m) * k->one);
    it->dE = fxs(k->sx * (2 * dx + 1) * k->one);
    it->dd = fxs(2 * k->sx * k->one);
}

/// n pixels on, as if stepped.
static inline void cit_skip(cit_t *it, uint32_t n)
{
    if (!n) return;
    it->E = (int32_t)((uint32_t)it->E + n * (uint32_t)it->dE + (uint32_t)it->dd * (n * (n - 1) / 2));
    it->dE = (int32_t)((uint32_t)it->dE + n * (uint32_t)it->dd);
}

static inline uint32_t cit_next(const circ_t *k, cit_t *it)
{
    uint32_t v = cov_of(k, it->E);
    it->E += it->dE; it->dE += it->dd;
    return v;
}

static inline void blend1(uint8_t *q, const paint_t *p, uint32_t a)
{
    if (a >= 255) { q[0] = p->r; q[1] = p->g; q[2] = p->b; }
    else if (a) {
        uint32_t ka = 255 - a;
        q[0] = shape_div255(p->r * a + q[0] * ka);
        q[1] = shape_div255(p->g * a + q[1] * ka);
        q[2] = shape_div255(p->b * a + q[2] * ka);
    }
}

#if GFX_BANDS
// ----- the same circle in whole numbers: the chips with no frame buffer have no FPU either (the ESP32-C6: a float
// multiply is 57 cycles, a square root 530, and a band wants several of each for every row of every shape). Places and
// radii are 16.16 px, their squares 32.32 in 64 bits: finer than a float's 24 bits. -----

static inline int32_t toq(float v) { return (int32_t)(v * 65536 + (v >= 0 ? 0.5f : -0.5f)); }
#define QMID(y) (((int32_t)(y) << 16) + 32768)      // a pixel's middle
static inline int qfloor(int32_t v) { return v >> 16; }
static inline int qceil(int32_t v) { return (v + 65535) >> 16; }
static inline uint32_t mulhi(uint32_t a, uint32_t b) { return (uint32_t)(((uint64_t)a * b) >> 32); }

// √v: 1/√x from its seven highest bits, two Newton steps, times x (a relative error of 2⁻²⁶)
static uint32_t qsqrt(uint64_t v)
{
    static const FAST_DATA uint16_t R[96] = {
    65030, 64052, 63117, 62222, 61363, 60540, 59748, 58987, 58254, 57548, 56867, 56210, 55574, 54960, 54366, 53791,
    53233, 52693, 52169, 51660, 51165, 50685, 50218, 49763, 49321, 48890, 48470, 48061, 47663, 47273, 46894, 46523,
    46161, 45807, 45462, 45124, 44793, 44470, 44153, 43843, 43540, 43243, 42951, 42666, 42386, 42112, 41843, 41579,
    41320, 41065, 40816, 40571, 40330, 40093, 39861, 39632, 39408, 39187, 38970, 38756, 38546, 38340, 38136, 37936,
    37739, 37545, 37354, 37166, 36980, 36798, 36618, 36441, 36266, 36093, 35924, 35756, 35591, 35428, 35267, 35109,
    34953, 34798, 34646, 34496, 34347, 34201, 34056, 33913, 33772, 33633, 33496, 33360, 33225, 33093, 32962, 32832 };
    if (!v) return 0;
    const uint32_t top = (uint32_t)(v >> 32);
    const int s = top ? __builtin_clz(top) & ~1 : 32 + (__builtin_clz((uint32_t)v) & ~1);
    const uint32_t x = (uint32_t)((v << s) >> 32);              // [¼, 1) · 2³²
    uint32_t y = (uint32_t)R[(x >> 25) - 32] << 15;             // 2.30
    y = mulhi(y, (3u << 28) - mulhi(x, mulhi(y, y))) << 3;
    y = mulhi(y, (3u << 28) - mulhi(x, mulhi(y, y))) << 3;
    const uint32_t r = mulhi(x, y);                             // √x, 2.30
    const int d = s / 2 - 2;
    return d > 0 ? (r + (1u << (d - 1))) >> d : r << -d;
}

typedef struct { circ_t k; int64_t O, I, M; } circq_t;          // (exact: a circle) its limits and m², 32.32

static void circq_init(circq_t *q, float m)
{
    circ_t *k = &q->k;
    memset(k, 0, sizeof *k);
    const int32_t mq = toq(m);
    k->exact = true;
    k->small = !(m >= 1);
    k->K = k->small ? 0 : (int32_t)((1u << 30) / (uint32_t)mq * 65536ull + ((uint64_t)((1u << 30) % (uint32_t)mq) << 16) / (uint32_t)mq);
    int sh = 8;
    while (sh > 0 && ((int64_t)(mq + 131072) << sh) >= 536870912) sh--;
    k->sh = sh;
    k->mq = mq;
    q->M = (int64_t)mq * mq;
    k->m2q = (int32_t)(q->M >> (16 - sh));
    q->O = (int64_t)(mq + 32768) * (mq + 32768);
    q->I = mq > 32768 ? (int64_t)(mq - 32768) * (mq - 32768) : -1;
}

/// circ_row: the circle round cx, its centre dy above the row's middle.
static bool circq_row(const circq_t *q, int32_t cx, int32_t dy, int *s0, int *s1, int *f0, int *f1)
{
    const int64_t d2 = (int64_t)dy * dy, rem = q->O - d2, ri = q->I - d2;
    if (rem <= 0) return false;
    const int32_t h = (int32_t)qsqrt((uint64_t)rem);
    *s0 = qfloor(cx - h - 32768) + 1;
    *s1 = qceil(cx + h - 32768) - 1;
    if (*s0 > *s1) return false;
    if (ri >= 0) {
        const int32_t hi = (int32_t)qsqrt((uint64_t)ri);
        *f0 = qceil(cx - hi - 32768);
        *f1 = qfloor(cx + hi - 32768);
        if (*f0 < *s0) *f0 = *s0;
        if (*f1 > *s1) *f1 = *s1;
    } else { *f0 = *s1 + 1; *f1 = *s1; }
    return true;
}

static inline int32_t in32(int64_t v) { return v > 2000000000 ? 2000000000 : v < -2000000000 ? -2000000000 : (int32_t)v; }
static inline void citq_start(const circq_t *q, cit_t *it, int32_t cx, int32_t dy, int x)
{
    const int32_t dx = QMID(x) - cx;
    const int sh = q->k.sh;
    it->E = in32(((int64_t)dx * dx + (int64_t)dy * dy - q->M) >> (16 - sh));
    it->dE = in32(((int64_t)dx * 2 + 65536) << sh);
    it->dd = 1 << (17 + sh);
}

/// At pixel x as if stepped there from `from`. A start rounds, so a rim starts where it does in the whole picture, however
/// the rectangles sent cut it: the same pixel must come out of any of them.
static inline void citq_from(const circq_t *q, cit_t *it, int32_t cx, int32_t dy, int from, int x)
{
    citq_start(q, it, cx, dy, from);
    cit_skip(it, (uint32_t)(x - from));
}

static void circq_aa(ctx_t *c, int y, const circq_t *k, int32_t cx, int32_t dy, int x0, int x1, const paint_t *p)
{
    const int from = x0;
    if (x0 >= x1 || !clipx(c, y, &x0, &x1)) return;
    uint8_t *q = at(c, x0, y);
    cit_t it;
    citq_from(k, &it, cx, dy, from, x0);
    for (int x = x0; x < x1; x++, q += 3) blend1(q, p, alpha_of(p, cit_next(&k->k, &it)));
}

static void circq_part(ctx_t *c, int y, const circq_t *k, int32_t cx, int32_t dy, int lo, int hi, const paint_t *p)
{
    int s0, s1, f0, f1;
    if (!circq_row(k, cx, dy, &s0, &s1, &f0, &f1)) return;
    if (s0 < lo) s0 = lo;
    if (s1 > hi) s1 = hi;
    if (s0 > s1) return;
    if (f0 < s0) f0 = s0;
    if (f1 > s1) f1 = s1;
    if (f0 <= f1) {
        circq_aa(c, y, k, cx, dy, s0, f0, p);
        span_cov(c, y, f0, f1 + 1, p, 4096);
        circq_aa(c, y, k, cx, dy, f1 + 1, s1 + 1, p);
    } else circq_aa(c, y, k, cx, dy, s0, s1 + 1, p);
}
#endif

// pixels [x0, x1) of row y on the circle's rim, blended
static void circ_aa(ctx_t *c, int y, float py, const circ_t *k, float cx, float cy, int x0, int x1, const paint_t *p)
{
    const int from = x0;
    if (x0 >= x1 || !clipx(c, y, &x0, &x1)) return;
    mark(c, y, x0, x1);
    uint8_t *q = at(c, x0, y);
    cit_t it;
    for (int x = x0; x < x1;) {
        int n = x1 - x, at0 = x;
#if GFX_BANDS                               // (where the rim starts, not the clip: citq_from)
        at0 = k->exact ? from : from + ((x - from) & ~15);
        if (!k->exact && n > at0 + 16 - x) n = at0 + 16 - x;
#else
        (void)from;
        if (!k->exact && n > 16) n = 16;    // an ellipse's steps aren't exact: start again every 16 pixels
#endif
        cit_start(k, &it, cx, cy, py, at0);
        cit_skip(&it, (uint32_t)(x - at0));
        for (int i = 0; i < n; i++, q += 3) blend1(q, p, alpha_of(p, cit_next(k, &it)));
        x += n;
    }
}

// the circle's row y, restricted to pixels [lo, hi]
static void circ_part(ctx_t *c, int y, float py, const circ_t *k, float cx, float cy, int lo, int hi, const paint_t *p)
{
    int s0, s1, f0, f1;
    if (!circ_row(k, cx, cy, py, &s0, &s1, &f0, &f1)) return;
    if (s0 < lo) s0 = lo;
    if (s1 > hi) s1 = hi;
    if (s0 > s1) return;
    if (f0 < s0) f0 = s0;
    if (f1 > s1) f1 = s1;
    if (f0 <= f1) {
        circ_aa(c, y, py, k, cx, cy, s0, f0, p);
        span_cov(c, y, f0, f1 + 1, p, 4096);
        circ_aa(c, y, py, k, cx, cy, f1 + 1, s1 + 1, p);
    } else circ_aa(c, y, py, k, cx, cy, s0, s1 + 1, p);
}

// ----- filled shapes -----

#define MAXR 8000.0f   // radii past this (16 000 px shapes) aren't drawn: E's fixed point has the room up to here
#define MAXW 2000.0f   // the same for a stroke's half width (its distance across is in 1/2²⁰ px)

static void ellipse(ctx_t *c, float cx, float cy, float rx, float ry, const paint_t *p)
{
    if (!(rx > 0) || !(ry > 0) || !okf(cx) || !okf(cy) || !(rx <= MAXR) || !(ry <= MAXR) || !p->aq) return;
#if GFX_BANDS
    if (rx == ry) {
        circq_t k;
        circq_init(&k, rx);
        const int32_t qx = toq(cx), qy = toq(cy), hy = k.k.mq + 32768;
        int y0 = qfloor(qy - hy - 32768) + 1, y1 = qceil(qy + hy - 32768) - 1;
        if (y0 < c->cy0) y0 = c->cy0;
        if (y1 > c->cy1 - 1) y1 = c->cy1 - 1;
        for (int y = y0; y <= y1; y++) circq_part(c, y, &k, qx, QMID(y) - qy, -32768, 32767, p);
        return;
    }
#endif
    circ_t k;
    circ_init(&k, rx, ry);
    // gfx.c drew within cx ± (rx + 1), cy ± (ry + 1); a long thin ellipse's coverage ramp can reach past that
    int bx0 = ifloor(cx - rx - 1), bx1 = iceil(cx + rx + 1), by0 = ifloor(cy - ry - 1), by1 = iceil(cy + ry + 1);
    float hy = sqrtf(k.O / k.sy);
    int y0 = ifloor(cy - hy - 0.5f) + 1, y1 = iceil(cy + hy - 0.5f) - 1;
    if (y0 < by0) y0 = by0;
    if (y1 > by1) y1 = by1;
    if (y0 < c->cy0) y0 = c->cy0;
    if (y1 > c->cy1 - 1) y1 = c->cy1 - 1;
    for (int y = y0; y <= y1; y++) circ_part(c, y, y + 0.5f, &k, cx, cy, bx0, bx1, p);
}

static void rrect(ctx_t *c, float x, float y, float w, float h, float r, const paint_t *p)
{
    if (!okf(x) || !okf(y) || !okf(w) || !okf(h) || !okf(r) || !(w > 0) || !(h > 0) || !p->aq) return;
    float hm = 0.5f * (w < h ? w : h);
    if (r > hm) r = hm;
    if (!(r > 0)) r = 0;
    if (r > MAXR) r = MAXR;
    float cx = x + w / 2, cy = y + h / 2, hx = w / 2 - r, hy = h / 2 - r;
    // columns: some coverage [s0, s1], inside [f0, f1]; a straight edge's ramp is at most one pixel
    int s0 = ifloor(x), s1 = iceil(x + w) - 1, f0 = iceil(x), f1 = ifloor(x + w) - 1;
    if (s0 > s1) return;
    // the middle of a corner row (between the corners' centres)
    int m0 = iceil(cx - hx - 0.5f), m1 = ifloor(cx + hx - 0.5f);
    int y0 = ifloor(y), y1 = iceil(y + h) - 1;
    if (y0 < c->cy0) y0 = c->cy0;
    if (y1 > c->cy1 - 1) y1 = c->cy1 - 1;
    float hw1 = w / 2 + 0.5f;
    uint32_t cl = 4096, cr = 4096;   // coverage of the edge columns s0 and s1
    {
        float v = hw1 - fabsf(s0 + 0.5f - cx);
        cl = v <= 0 ? 0 : v >= 1 ? 4096 : (uint32_t)(v * 4096 + 0.5f);
        v = hw1 - fabsf(s1 + 0.5f - cx);
        cr = v <= 0 ? 0 : v >= 1 ? 4096 : (uint32_t)(v * 4096 + 0.5f);
    }
#if GFX_BANDS
    circq_t k;
    bool have = false;                                // (most bands of a card have no corner)
    const int32_t Cy = toq(cy), Hy = toq(hy), R = toq(r), Xl = toq(cx - hx), Xr = toq(cx + hx);
    // Without a clip a row, what is the same on many rows is filled as blocks: the columns between the corners over every
    // whole row, then the straight rows' two sides. A band between the corners ends there.
    const bool plain = f0 <= f1 && R >= 32768 && !c->round && !c->rx0;
    const bool lc = s0 < c->cx1 && m0 > c->cx0, rc = m1 + 1 < c->cx1 && s1 >= c->cx0;     // the corners' columns in this band
    if (plain) {
        const int32_t lim = Hy + R - 32768;           // |dy| up to here: the row is covered whole
        int a = qceil(Cy - lim - 32768), b = qfloor(Cy + lim - 32768) + 1;
        if (a < y0) a = y0;
        if (b > y1 + 1) b = y1 + 1;
        if (a < b) block_cov(c, a, b, m0, m1 + 1, p, 4096);
        for (int yy = y0; yy <= y1; yy++) {           // (the first and last row, when they are covered in part)
            if (yy == a && a < b) { yy = b - 1; continue; }
            const int32_t dy = QMID(yy) - Cy, v = R + 32768 - ((dy < 0 ? -dy : dy) - Hy);
            if (v > 0) span_cov(c, yy, m0, m1 + 1, p, v >= 65536 ? 4096 : (uint32_t)(v + 8) >> 4);
        }
        if (!lc && !rc) return;
    }
    for (int yy = y0; yy <= y1; yy++) {
        const int32_t dy = QMID(yy) - Cy, qy = (dy < 0 ? -dy : dy) - Hy, v = R + 32768 - qy;
        if (qy <= 0 && plain) {                       // every straight row at once
            int n = ((Hy - dy) >> 16) + 1;
            if (n > y1 - yy + 1) n = y1 - yy + 1;
            block_cov(c, yy, yy + n, s0, f0, p, cl);
            block_cov(c, yy, yy + n, f0, m0, p, 4096);
            block_cov(c, yy, yy + n, m1 + 1, f1 + 1, p, 4096);
            block_cov(c, yy, yy + n, f1 + 1, s1 + 1, p, cr);
            yy += n - 1;
            continue;
        }
        if (qy > 0 && v <= 0) continue;
        const uint32_t cy8 = v >= 65536 ? 4096 : (uint32_t)(v + 8) >> 4;
        if (qy > 0) {
            if (!have) { circq_init(&k, r); have = true; }
            const int a = m0 > s0 ? m0 : s0, b = m1 < s1 ? m1 : s1;
            if (a <= b && !plain) span_cov(c, yy, a, b + 1, p, cy8);
            const int32_t d = dy < 0 ? dy + Hy : dy - Hy;
            if (lc) circq_part(c, yy, &k, Xl, d, s0, m0 - 1, p);
            if (rc) circq_part(c, yy, &k, Xr, d, m1 + 1, s1, p);
        } else if (f0 <= f1) {
            if (s0 < f0) span_cov(c, yy, s0, f0, p, cl < cy8 ? cl : cy8);
            span_cov(c, yy, f0, f1 + 1, p, cy8);
            if (s1 > f1) span_cov(c, yy, f1 + 1, s1 + 1, p, cr < cy8 ? cr : cy8);
        } else
            for (int px = s0; px <= s1; px++) {
                float u = hw1 - fabsf(px + 0.5f - cx);
                uint32_t cc = u <= 0 ? 0 : u >= 1 ? 4096 : (uint32_t)(u * 4096 + 0.5f);
                span_cov(c, yy, px, px + 1, p, cc < cy8 ? cc : cy8);
            }
    }
    return;
#endif
    circ_t kf;
    circ_init(&kf, r, r);
    for (int yy = y0; yy <= y1; yy++) {
        float py = yy + 0.5f, qy = fabsf(py - cy) - hy;
        if (qy <= 0) {
            // a straight row: min(column coverage, row coverage); the row's is 1 unless r < ½
            float v = r + 0.5f - qy;
            uint32_t cy8 = v >= 1 ? 4096 : (uint32_t)(v * 4096 + 0.5f);
            if (f0 <= f1) {
                if (s0 < f0) span_cov(c, yy, s0, f0, p, cl < cy8 ? cl : cy8);
                span_cov(c, yy, f0, f1 + 1, p, cy8);
                if (s1 > f1) span_cov(c, yy, f1 + 1, s1 + 1, p, cr < cy8 ? cr : cy8);
            } else {
                // narrower than a pixel or two: each column on its own
                for (int px = s0; px <= s1; px++) {
                    float u = hw1 - fabsf(px + 0.5f - cx);
                    uint32_t cc = u <= 0 ? 0 : u >= 1 ? 4096 : (uint32_t)(u * 4096 + 0.5f);
                    span_cov(c, yy, px, px + 1, p, cc < cy8 ? cc : cy8);
                }
            }
        } else {
            float v = r + 0.5f - qy;
            if (v <= 0) continue;
            uint32_t crow = v >= 1 ? 4096 : (uint32_t)(v * 4096 + 0.5f);
            float ccy = py < cy ? cy - hy : cy + hy;
            int a = m0 > s0 ? m0 : s0, b = m1 < s1 ? m1 : s1;
            if (a <= b) span_cov(c, yy, a, b + 1, p, crow);
            circ_part(c, yy, py, &kf, cx - hx, ccy, s0, m0 - 1, p);   // m0 ≤ m1 + 1 always
            circ_part(c, yy, py, &kf, cx + hx, ccy, m1 + 1, s1, p);
        }
    }
}

// ----- arcs and rings: per row, the outer and inner circles, the two caps and the sweep's two rays cut the row
// into at most 19 pieces; each is inside, outside or on an edge as a whole -----

#define TAU 6.28318531f

enum { OUT, EDGE, IN };
static inline int klass(int x, bool on, int s0, int s1, int f0, int f1)
{
    if (!on || x < s0 || x > s1) return OUT;
    return x >= f0 && x <= f1 ? IN : EDGE;
}

typedef struct {
    float cx, cy, ro, ri, hw;            // the sweep's outer and inner radius, half its width
    float d0x, d0y, d1x, d1y;            // the ends' directions
    float p0x, p0y, p1x, p1y;            // the caps' centres
    float i0, i1;                        // where the ends' rays cross a row: dx for one dy
    int y0, y1;                          // the rows it reaches
    int full, wide;
} arc_t;

static bool arc_prep(arc_t *A, float cx, float cy, float r, float w, float a0, float a1)
{
    if (!okf(cx) || !okf(cy) || !okf(a0) || !okf(a1) || !(w > 0) || !(r >= 0) || !(r + w / 2 <= MAXR)) return false;
    if (a1 < a0) { float t = a0; a0 = a1; a1 = t; }
    bool full = a1 - a0 >= TAU;
    float hw = w / 2, ro = r + hw, ri = r - hw;
    float d0x = cosf(a0), d0y = sinf(a0), d1x = cosf(a1), d1y = sinf(a1);
    float p0x = cx + r * d0x, p0y = cy + r * d0y, p1x = cx + r * d1x, p1y = cy + r * d1y;
    float i0 = fabsf(d0y) > 1e-7f ? d0x / d0y : 0, i1 = fabsf(d1y) > 1e-7f ? d1x / d1y : 0;
    float hy = ro + 0.5f;
    int y0 = ifloor(cy - hy - 0.5f) + 1, y1 = iceil(cy + hy - 0.5f) - 1;
    if (!full) {
        // only the rows the sweep and its caps reach (a scroll indicator's short arc is a few dozen rows of the
        // circle's 466): the ends at both radii and the caps, and the top or bottom of the circle if it sweeps past
        float ya = fminf(fminf(p0y, p1y) - hw, fminf(cy + ro * d0y, cy + ro * d1y));
        float yb = fmaxf(fmaxf(p0y, p1y) + hw, fmaxf(cy + ro * d0y, cy + ro * d1y));
        ya = fminf(ya, fminf(cy + ri * d0y, cy + ri * d1y));
        yb = fmaxf(yb, fmaxf(cy + ri * d0y, cy + ri * d1y));
        const float up = -TAU / 4, down = TAU / 4;
        if (up + TAU * ceilf((a0 - up) / TAU) <= a1) ya = cy - ro;
        if (down + TAU * ceilf((a0 - down) / TAU) <= a1) yb = cy + ro;
        int ty0 = ifloor(ya - 1.5f), ty1 = iceil(yb + 1.5f);
        if (ty0 > y0) y0 = ty0;
        if (ty1 < y1) y1 = ty1;
    }
    *A = (arc_t){ cx, cy, ro, ri, hw, d0x, d0y, d1x, d1y, p0x, p0y, p1x, p1y, i0, i1, y0, y1, full, a1 - a0 > TAU / 2 };
    return true;
}

#if GFX_BANDS
static void arc_rows(ctx_t *c, const arc_t *A, const paint_t *p)      // in whole numbers (circq_t); the float one is below
{
    const bool full = A->full, wide = A->wide;
    int y0 = A->y0, y1 = A->y1;
    if (y0 < c->cy0) y0 = c->cy0;
    if (y1 > c->cy1 - 1) y1 = c->cy1 - 1;
    if (y0 > y1) return;
    circq_t ko, ki, kc;
    circq_init(&ko, A->ro);
    const bool has_in = A->ri > -0.5f;
    if (has_in) circq_init(&ki, A->ri);
    const int32_t cx = toq(A->cx), cy = toq(A->cy);
    int32_t p0x = 0, p0y = 0, p1x = 0, p1y = 0, i0 = 0, i1 = 0, d0x = 0, d0y = 0, d1x = 0, d1y = 0;
    bool r0 = false, r1 = false;
    if (!full) {
        circq_init(&kc, A->hw);
        p0x = toq(A->p0x); p0y = toq(A->p0y); p1x = toq(A->p1x); p1y = toq(A->p1y);
        d0x = fx16(A->d0x * 16384); d0y = fx16(A->d0y * 16384); d1x = fx16(A->d1x * 16384); d1y = fx16(A->d1y * 16384);   // 2.30
        r0 = d0y > 107 || d0y < -107; r1 = d1y > 107 || d1y < -107;                                                     // (1e-7)
        i0 = fx16(A->i0); i1 = fx16(A->i1);
    }
    for (int y = y0; y <= y1; y++) {
        const int32_t vy = QMID(y) - cy, ay = QMID(y) - p0y, by = QMID(y) - p1y;
        int os0, os1, of0, of1, is0 = 0, is1 = -1, if0 = 0, if1 = -1;
        int as0 = 0, as1 = -1, af0 = 0, af1 = -1, bs0 = 0, bs1 = -1, bf0 = 0, bf1 = -1;
        if (!circq_row(&ko, cx, vy, &os0, &os1, &of0, &of1)) continue;
        // the clip first: what lies outside the band's columns needs no pieces
        int lo = os0 > c->cx0 ? os0 : c->cx0, hi1 = os1 + 1 < c->cx1 ? os1 + 1 : c->cx1;
        if (lo >= hi1) continue;
        const bool hi = has_in && circq_row(&ki, cx, vy, &is0, &is1, &if0, &if1);
        bool ha = false, hb = false;
        int cut[22], nc = 0, from = os0;              // from: where the first piece starts, were it not for the clip
        #define CUT(v) do { const int v_ = (v); if (v_ > lo && v_ < hi1) cut[nc++] = v_; else if (v_ <= lo && v_ > from) from = v_; } while (0)
        cut[nc++] = lo; cut[nc++] = hi1;
        CUT(of0); CUT(of1 + 1);
        if (hi) { CUT(is0); CUT(if0); CUT(if1 + 1); CUT(is1 + 1); }
        if (!full) {
            ha = circq_row(&kc, p0x, ay, &as0, &as1, &af0, &af1);
            hb = circq_row(&kc, p1x, by, &bs0, &bs1, &bf0, &bf1);
            if (ha) { CUT(as0); CUT(af0); CUT(af1 + 1); CUT(as1 + 1); }
            if (hb) { CUT(bs0); CUT(bf0); CUT(bf1 + 1); CUT(bs1 + 1); }
            if (r0) CUT((int)((cx + (((int64_t)vy * i0) >> 16) + 32767) >> 16));
            if (r1) CUT((int)((cx + (((int64_t)vy * i1) >> 16) + 32767) >> 16));
        }
        #undef CUT
        for (int i = 1; i < nc; i++) {
            int v = cut[i], j = i - 1;
            while (j >= 0 && cut[j] > v) { cut[j + 1] = cut[j]; j--; }
            cut[j + 1] = v;
        }
        for (int i = 0; i + 1 < nc; i++) {
            int xa = cut[i], xb = cut[i + 1];
            if (xa >= xb) continue;
            bool in_sweep = true;
            int ka = OUT, kb = OUT, ko_ = OUT, ki_ = OUT;
            ko_ = klass(xa, true, os0, os1, of0, of1);
            ki_ = klass(xa, hi, is0, is1, if0, if1);
            if (!full) {
                ka = klass(xa, ha, as0, as1, af0, af1);
                kb = klass(xa, hb, bs0, bs1, bf0, bf1);
                if (ki_ == IN && ka == OUT && kb == OUT) continue;     // the hole, by far the widest piece
                const int32_t vx = QMID(xa) - cx;
                const bool c0 = (int64_t)d0x * vy - (int64_t)d0y * vx >= 0, c1 = (int64_t)vx * d1y - (int64_t)vy * d1x >= 0;
                in_sweep = wide ? (c0 || c1) : (c0 && c1);
            }
            if (in_sweep) {
                if (ko_ == OUT || ki_ == IN) continue;
                if (ko_ == IN && ki_ == OUT) { span_cov(c, y, xa, xb, p, 4096); continue; }
            } else {
                if (ka == OUT && kb == OUT) continue;
                if (ka == IN || kb == IN) { span_cov(c, y, xa, xb, p, 4096); continue; }
            }
            const int at0 = i ? xa : from;
            if (!clipx(c, y, &xa, &xb)) continue;
            uint8_t *q = at(c, xa, y);
            cit_t io = { 0, 0, 0 }, ii = io;
            const circq_t *k1 = NULL, *k2 = NULL;                       // the one or two rims this piece is on
            if (in_sweep) {
                if (ko_ == EDGE) { k1 = &ko; citq_from(k1, &io, cx, vy, at0, xa); }
                if (ki_ == EDGE) { k2 = &ki; citq_from(k2, &ii, cx, vy, at0, xa); }
                for (int x = xa; x < xb; x++, q += 3) {
                    uint32_t v = k1 ? cit_next(&k1->k, &io) : 4096;
                    if (k2) { uint32_t u = 4096 - cit_next(&k2->k, &ii); if (u < v) v = u; }
                    blend1(q, p, alpha_of(p, v));
                }
            } else {
                if (ka == EDGE) { k1 = &kc; citq_from(k1, &io, p0x, ay, at0, xa); }
                if (kb == EDGE) { k2 = &kc; citq_from(k2, &ii, p1x, by, at0, xa); }
                for (int x = xa; x < xb; x++, q += 3) {
                    uint32_t v = k1 ? cit_next(&k1->k, &io) : 0;
                    if (k2) { uint32_t u = cit_next(&k2->k, &ii); if (u > v) v = u; }
                    blend1(q, p, alpha_of(p, v));
                }
            }
        }
    }
}
#else
static void arc_rows(ctx_t *c, const arc_t *A, const paint_t *p)
{
    const float cx = A->cx, cy = A->cy, d0x = A->d0x, d0y = A->d0y, d1x = A->d1x, d1y = A->d1y;
    const float p0x = A->p0x, p0y = A->p0y, p1x = A->p1x, p1y = A->p1y, i0 = A->i0, i1 = A->i1;
    const bool full = A->full, wide = A->wide;
    circ_t ko, ki, kc;
    circ_init(&ko, A->ro, A->ro);
    bool has_in = A->ri > -0.5f;
    if (has_in) circ_init(&ki, A->ri, A->ri);
    circ_init(&kc, A->hw, A->hw);
    int y0 = A->y0, y1 = A->y1;
    if (y0 < c->cy0) y0 = c->cy0;
    if (y1 > c->cy1 - 1) y1 = c->cy1 - 1;
    for (int y = y0; y <= y1; y++) {
        float py = y + 0.5f, vy = py - cy;
        int os0, os1, of0, of1, is0 = 0, is1 = -1, if0 = 0, if1 = -1;
        int as0 = 0, as1 = -1, af0 = 0, af1 = -1, bs0 = 0, bs1 = -1, bf0 = 0, bf1 = -1;
        if (!circ_row(&ko, cx, cy, py, &os0, &os1, &of0, &of1)) continue;
        bool hi = has_in && circ_row(&ki, cx, cy, py, &is0, &is1, &if0, &if1);
        bool ha = false, hb = false;
        int cut[20], nc = 0;
        cut[nc++] = os0; cut[nc++] = of0; cut[nc++] = of1 + 1; cut[nc++] = os1 + 1;
        if (hi) { cut[nc++] = is0; cut[nc++] = if0; cut[nc++] = if1 + 1; cut[nc++] = is1 + 1; }
        if (!full) {
            ha = circ_row(&kc, p0x, p0y, py, &as0, &as1, &af0, &af1);
            hb = circ_row(&kc, p1x, p1y, py, &bs0, &bs1, &bf0, &bf1);
            if (ha) { cut[nc++] = as0; cut[nc++] = af0; cut[nc++] = af1 + 1; cut[nc++] = as1 + 1; }
            if (hb) { cut[nc++] = bs0; cut[nc++] = bf0; cut[nc++] = bf1 + 1; cut[nc++] = bs1 + 1; }
            // where the rays cross this row: the first pixel whose centre is past them
            if (fabsf(d0y) > 1e-7f) cut[nc++] = iceil(cx + vy * i0 - 0.5f);
            if (fabsf(d1y) > 1e-7f) cut[nc++] = iceil(cx + vy * i1 - 0.5f);
        }
        for (int i = 1; i < nc; i++) {                // sort (≤ 20) and keep them within the outer circle's row
            int v = cut[i], j = i - 1;
            while (j >= 0 && cut[j] > v) { cut[j + 1] = cut[j]; j--; }
            cut[j + 1] = v;
        }
        for (int i = 0; i + 1 < nc; i++) {
            int xa = cut[i] < os0 ? os0 : cut[i], xb = cut[i + 1] > os1 + 1 ? os1 + 1 : cut[i + 1];
            if (xa >= xb) continue;
            float px = xa + 0.5f, vx = px - cx;
            bool in_sweep = true;
            if (!full) {
                bool c0 = d0x * vy - d0y * vx >= 0, c1 = vx * d1y - vy * d1x >= 0;
                in_sweep = wide ? (c0 || c1) : (c0 && c1);
            }
            int ka = OUT, kb = OUT, ko_ = OUT, ki_ = OUT;
            if (in_sweep) {
                ko_ = klass(xa, true, os0, os1, of0, of1);
                ki_ = klass(xa, hi, is0, is1, if0, if1);
                if (ko_ == OUT || ki_ == IN) continue;
                if (ko_ == IN && ki_ == OUT) { span_cov(c, y, xa, xb, p, 4096); continue; }
            } else {
                ka = klass(xa, ha, as0, as1, af0, af1);
                kb = klass(xa, hb, bs0, bs1, bf0, bf1);
                if (ka == OUT && kb == OUT) continue;
                if (ka == IN || kb == IN) { span_cov(c, y, xa, xb, p, 4096); continue; }
            }
            if (!clipx(c, y, &xa, &xb)) continue;
            mark(c, y, xa, xb);
            cit_t io = { 0, 0, 0 }, ii = io, ia = io, ib = io;
            if (in_sweep) {
                if (ko_ == EDGE) cit_start(&ko, &io, cx, cy, py, xa);
                if (ki_ == EDGE) cit_start(&ki, &ii, cx, cy, py, xa);
            } else {
                if (ka == EDGE) cit_start(&kc, &ia, p0x, p0y, py, xa);
                if (kb == EDGE) cit_start(&kc, &ib, p1x, p1y, py, xa);
            }
            uint8_t *q = at(c, xa, y);
            for (int x = xa; x < xb; x++, q += 3) {
                uint32_t v;
                if (in_sweep) {
                    v = ko_ == EDGE ? cit_next(&ko, &io) : 4096;
                    if (ki_ == EDGE) { uint32_t u = 4096 - cit_next(&ki, &ii); if (u < v) v = u; }
                } else {
                    v = ka == EDGE ? cit_next(&kc, &ia) : 0;
                    if (kb == EDGE) { uint32_t u = cit_next(&kc, &ib); if (u > v) v = u; }
                }
                uint32_t a = alpha_of(p, v);
                if (a >= 255) { q[0] = p->r; q[1] = p->g; q[2] = p->b; }
                else if (a) {
                    uint32_t k = 255 - a;
                    q[0] = shape_div255(p->r * a + q[0] * k);
                    q[1] = shape_div255(p->g * a + q[1] * k);
                    q[2] = shape_div255(p->b * a + q[2] * k);
                }
            }
        }
    }
}

#endif

static void arc(ctx_t *c, float cx, float cy, float r, float w, float a0, float a1, const paint_t *p)
{
    arc_t A;
    if (p->aq && arc_prep(&A, cx, cy, r, w, a0, a1)) arc_rows(c, &A, p);
}

// ----- strokes: per row, each segment that reaches it adds its body (|distance across| is linear along the row)
// and its end caps (circles) into a row of alphas, keeping the largest; then the row is blended once, so joins
// don't double up -----

typedef struct {
    float ax, ay, bx, by;   // A and B − A
    float itx, il2;         // L² / bx: x per unit of t; 1 / L²
    float nx, ny, inx;      // unit normal, 1 / nx
    float ylo, yhi;
    bool deg, tflat, nflat; // zero length; t (or the distance across) doesn't change along a row
} seg_t;

// pixels whose centres are in [lo, hi] / in (lo, hi)
static inline void px_closed(float lo, float hi, int *a, int *b) { *a = iceil(lo - 0.5f); *b = ifloor(hi - 0.5f); }
static inline void px_open(float lo, float hi, int *a, int *b) { *a = ifloor(lo - 0.5f) + 1; *b = iceil(hi - 0.5f) - 1; }

static inline void put_iv(ctx_t *c, int a, int b)   // [a, b) written in abuf
{
    if (c->niv < MAXIV) { c->iv[c->niv][0] = a; c->iv[c->niv][1] = b; c->niv++; }
    else {   // full: fold into the last one (it covers everything between; abuf is zero in the gaps)
        if (a < c->iv[MAXIV - 1][0]) c->iv[MAXIV - 1][0] = a;
        if (b > c->iv[MAXIV - 1][1]) c->iv[MAXIV - 1][1] = b;
    }
}

static inline void amax(uint8_t *d, uint32_t v) { if (v > *d) *d = v; }

// a cap's pixels on this row, within [lo, hi]
static void cap_row(ctx_t *c, int y, float py, const circ_t *k, float cx, float cy, int lo, int hi, const paint_t *p)
{
    int s0, s1, f0, f1;
    if (!circ_row(k, cx, cy, py, &s0, &s1, &f0, &f1)) return;
    if (s0 < lo) s0 = lo;
    if (s1 > hi) s1 = hi;
#if GFX_BANDS
    // its two rims from where they start, whatever the clip (citq_from)
    int x0 = s0, x1 = s1 + 1;
    if (s0 > s1 || !clipx(c, y, &x0, &x1)) return;
    put_iv(c, x0, x1);
    if (f0 < s0) f0 = s0;
    if (f1 > s1) f1 = s1;
    if (f0 > f1) { f0 = s1 + 1; f1 = s1; }
    const int run[2][2] = { { s0, f0 }, { f1 + 1, s1 + 1 } };
    for (int i = 0; i < 2; i++) {
        const int a = run[i][0] > x0 ? run[i][0] : x0, e = run[i][1] < x1 ? run[i][1] : x1;
        if (a >= e) continue;
        cit_t it;
        cit_start(k, &it, cx, cy, py, run[i][0]);
        cit_skip(&it, (uint32_t)(a - run[i][0]));
        for (int x = a; x < e; x++) amax(&c->abuf[x], alpha_of(p, cit_next(k, &it)));
    }
    for (int x = f0 > x0 ? f0 : x0; x <= f1 && x < x1; x++) amax(&c->abuf[x], p->a8);
#else
    int b = s1 + 1;
    if (s0 >= b || !clipx(c, y, &s0, &b)) return;
    s1 = b - 1;
    put_iv(c, s0, b);
    if (f0 < s0) f0 = s0;
    if (f1 > s1) f1 = s1;
    cit_t it;
    int e = f0 <= f1 ? f0 : b;
    if (s0 < e) {
        cit_start(k, &it, cx, cy, py, s0);
        for (int x = s0; x < e; x++) amax(&c->abuf[x], alpha_of(p, cit_next(k, &it)));
    }
    if (f0 <= f1) {
        for (int x = f0; x <= f1; x++) amax(&c->abuf[x], p->a8);
        if (f1 + 1 < b) {
            cit_start(k, &it, cx, cy, py, f1 + 1);
            for (int x = f1 + 1; x < b; x++) amax(&c->abuf[x], alpha_of(p, cit_next(k, &it)));
        }
    }
#endif
}

static void flush_row(ctx_t *c, int y, const paint_t *p)
{
    int n = c->niv;
    if (!n) return;
    for (int i = 1; i < n; i++) {
        int16_t a = c->iv[i][0], b = c->iv[i][1];
        int j = i - 1;
        while (j >= 0 && c->iv[j][0] > a) { c->iv[j + 1][0] = c->iv[j][0]; c->iv[j + 1][1] = c->iv[j][1]; j--; }
        c->iv[j + 1][0] = a; c->iv[j + 1][1] = b;
    }
    int i = 0;
    while (i < n) {
        int a = c->iv[i][0], b = c->iv[i][1];
        for (i++; i < n && c->iv[i][0] <= b; i++) if (c->iv[i][1] > b) b = c->iv[i][1];
        mark(c, y, a, b);
        uint8_t *q = at(c, a, y), *ab = c->abuf;
        for (int x = a; x < b;) {
            uint32_t v = ab[x];
            if (v >= 255) {
                int e = x + 1;
                while (e < b && ab[e] >= 255) ab[e++] = 0;
                ab[x] = 0;
                fill_rgb(q, e - x, p->r, p->g, p->b);
                q += 3 * (e - x); x = e;
                continue;
            }
            if (v) {
                ab[x] = 0;
                uint32_t k = 255 - v;
                q[0] = shape_div255(p->r * v + q[0] * k);
                q[1] = shape_div255(p->g * v + q[1] * k);
                q[2] = shape_div255(p->b * v + q[2] * k);
            }
            x++; q += 3;
        }
    }
    c->niv = 0;
}

static void stroke(ctx_t *c, const float *xy, int n, float w, const paint_t *p)
{
    if (n < 2 || !(w > 0) || !(w <= 2 * MAXW) || !p->aq) return;
    for (int i = 0; i < 2 * n; i++) if (!okf(xy[i])) return;
    float hw = w / 2, rs = hw + 0.5f, rf = hw - 0.5f;
    seg_t local[32], *sg = n - 1 <= 32 ? local : malloc((n - 1) * sizeof(seg_t));
    if (!sg) return;
    float ylo = 1e9f, yhi = -1e9f;
    for (int i = 0; i < n - 1; i++) {
        seg_t *s = &sg[i];
        s->ax = xy[2 * i]; s->ay = xy[2 * i + 1];
        s->bx = xy[2 * i + 2] - s->ax; s->by = xy[2 * i + 3] - s->ay;
        float l2 = s->bx * s->bx + s->by * s->by;
        s->deg = !(l2 > 1e-12f);
        s->tflat = fabsf(s->bx) < 1e-6f;
        s->itx = s->tflat ? 0 : l2 / s->bx;
        s->il2 = s->deg ? 0 : 1 / l2;
        float il = s->deg ? 0 : 1 / sqrtf(l2);
        s->nx = -s->by * il; s->ny = s->bx * il;
        s->nflat = fabsf(s->nx) < 1e-6f;
        s->inx = s->nflat ? 0 : 1 / s->nx;
        float ya = s->ay, yb = s->ay + s->by;
        s->ylo = (ya < yb ? ya : yb) - rs; s->yhi = (ya > yb ? ya : yb) + rs;
        if (s->ylo < ylo) ylo = s->ylo;
        if (s->yhi > yhi) yhi = s->yhi;
    }
    circ_t k;
    circ_init(&k, hw, hw);
    int y0 = ifloor(ylo), y1 = iceil(yhi);
    if (y0 < c->cy0) y0 = c->cy0;
    if (y1 > c->cy1 - 1) y1 = c->cy1 - 1;
    const int BIG = 1 << 20;
    int32_t rsq = fx16(rs * 16);   // hw + ½ in 1/2²⁰ px
    for (int y = y0; y <= y1; y++) {
        float py = y + 0.5f;
        c->niv = 0;
        for (int i = 0; i < n - 1; i++) {
            const seg_t *s = &sg[i];
            if (py <= s->ylo || py >= s->yhi) continue;
            float bxe = s->ax + s->bx, bye = s->ay + s->by;
            if (s->deg) { cap_row(c, y, py, &k, s->ax, s->ay, -BIG, BIG, p); continue; }
            float vy = py - s->ay;
            // the body: pixels with 0 ≤ t ≤ 1
            int z0, z1;
            bool a_left;                     // cap A is left of the body on this row
            if (!s->tflat) {
                float t0 = (vy * s->by - s->ax * s->bx) * s->il2;
                float pa = -t0 * s->itx, pb = (1 - t0) * s->itx;   // where t = 0 and t = 1
                a_left = pa <= pb;
                px_closed(a_left ? pa : pb, a_left ? pb : pa, &z0, &z1);
            } else {
                float t = vy * s->by * s->il2;
                a_left = true;
                if (t < 0) { cap_row(c, y, py, &k, s->ax, s->ay, -BIG, BIG, p); continue; }
                if (t > 1) { cap_row(c, y, py, &k, bxe, bye, -BIG, BIG, p); continue; }
                z0 = -BIG; z1 = BIG;
            }
            // caps on either side of the body
            if (a_left) {
                cap_row(c, y, py, &k, s->ax, s->ay, -BIG, z0 - 1, p);
                cap_row(c, y, py, &k, bxe, bye, z1 + 1, BIG, p);
            } else {
                cap_row(c, y, py, &k, bxe, bye, -BIG, z0 - 1, p);
                cap_row(c, y, py, &k, s->ax, s->ay, z1 + 1, BIG, p);
            }
            if (z0 > z1) continue;
            // the body's pixels: |distance across| < hw + ½ (some coverage), ≤ hw − ½ (inside)
            float pc = vy * s->ny - s->ax * s->nx;    // distance across at px = 0
            int b0, b1, i0 = 1, i1 = 0;
            if (!s->nflat) {
                float u = (-rs - pc) * s->inx, v = (rs - pc) * s->inx;
                px_open(u < v ? u : v, u < v ? v : u, &b0, &b1);
                if (rf > 0) {
                    u = (-rf - pc) * s->inx; v = (rf - pc) * s->inx;
                    px_closed(u < v ? u : v, u < v ? v : u, &i0, &i1);
                }
            } else {
                if (fabsf(pc) >= rs) continue;
                b0 = -BIG; b1 = BIG;
                if (fabsf(pc) <= rf) { i0 = -BIG; i1 = BIG; }
            }
            if (b0 < z0) b0 = z0;
            if (b1 > z1) b1 = z1;
            int be = b1 + 1;
            const int from = b0;
            if (b0 >= be || !clipx(c, y, &b0, &be)) continue;
            b1 = be - 1;
            put_iv(c, b0, be);
            if (i0 < b0) i0 = b0;
            if (i1 > b1) i1 = b1;
            // distance across in 1/2²⁰ px, stepped along the row
#if GFX_BANDS                               // (from the body's own start: citq_from)
            const int32_t st = s->nflat ? 0 : fx16(s->nx * 16);
            int32_t dq = s->nflat ? fx16(pc * 16) : (int32_t)((uint32_t)fx16(((from + 0.5f) * s->nx + pc) * 16) + (uint32_t)st * (uint32_t)(b0 - from));
#else
            (void)from;
            int32_t dq = fx16(((b0 + 0.5f) * s->nx + pc) * 16), st = fx16(s->nx * 16);
#endif
            uint8_t *ab = c->abuf;
            for (int x = b0; x <= b1; x++, dq += st) {
                if (x >= i0 && x <= i1) {          // inside: skip ahead
                    for (int j = x; j <= i1; j++) amax(&ab[j], p->a8);
                    dq += st * (i1 - x); x = i1;
                    continue;
                }
                int32_t v = (rsq - (dq < 0 ? -dq : dq)) >> 8;
                uint32_t cv = v < 0 ? 0 : v > 4096 ? 4096 : (uint32_t)v;
                amax(&ab[x], alpha_of(p, cv));
            }
        }
        flush_row(c, y, p);
    }
    if (sg != local) free(sg);
}

#if GFX_BANDS
// ----- thin lines that go from left to right (a chart's): stroke() above in integers, by columns -----
//
// The C6 has no FPU and stroke() works each segment, its caps and its square root out again in floats on every row of every
// band: the four lines of the panel's cards took 70 ms a frame, 83 % of the drawing (gfxprof, 2026-12-29). Here the points
// are 1/64 px, a column meets the one or two segments near it, and along it the distances are two sums a pixel. A pixel
// depends on the points alone, never on the band or the clip.

#define THIN_W 12.0f       // px wide, at most
#define THIN_SEG 400.0f    // a segment's reach each way: its products stay in 32 bits
#define THIN_AT 8000.0f
typedef struct { paint_t p; int32_t hw, n, xy[]; } thin_op;     // hw: half its width; all in 1/64 px
typedef struct {
    int i;                                   // which segment (-1: none)
    bool in;                                 // it reaches the band's rows
    int32_t ax, ay, bx, by, l2, ylo, yhi;    // A, B − A, its length squared, its rows with the caps
    int32_t slope, across;                   // by / bx in 1/2¹⁴; the band's half height on a column (0: a vertical one)
    uint32_t inv;                            // 2³² / its length
} tseg_t;

static uint32_t isqrt(uint32_t v)
{
    uint32_t r = 0;
    for (uint32_t b = 1u << 30; b; b >>= 2) {
        if (v >= r + b) { v -= r + b; r = (r >> 1) + b; }
        else r >>= 1;
    }
    return r;
}

static void thin_seg(tseg_t *s, int i, const int32_t *xy, int32_t R, int32_t top, int32_t bottom)
{
    s->i = i;
    s->ax = xy[2 * i]; s->ay = xy[2 * i + 1];
    s->bx = xy[2 * i + 2] - s->ax; s->by = xy[2 * i + 3] - s->ay;
    s->ylo = (s->by < 0 ? s->ay + s->by : s->ay) - R; s->yhi = (s->by < 0 ? s->ay : s->ay + s->by) + R;
    s->in = s->yhi > top && s->ylo < bottom;
    if (!s->in) return;
    s->l2 = s->bx * s->bx + s->by * s->by;
    const uint32_t len = isqrt((uint32_t)s->l2);
    s->inv = len ? 0xFFFFFFFFu / len : 0;
    s->slope = s->bx ? s->by * 16384 / s->bx : 0;
    s->across = s->bx ? (int32_t)((uint32_t)R * len / (uint32_t)s->bx) + 4 : 0;
}

static void thin(ctx_t *c, const thin_op *o)
{
    const paint_t *p = &o->p;
    const int32_t *xy = o->xy, R = o->hw + 32, inner = o->hw - 32, R2 = R * R, in2 = inner > 0 ? inner * inner : -1;
    const int32_t top = c->cy0 * 64, bottom = c->cy1 * 64;
    const uint32_t reach = (uint32_t)R << 6;                      // hw + ½, in 1/4096 px as a coverage is
    const int segs = o->n - 1;
    const bool cut = c->round || c->rx0;                          // a clip with rows of its own
    uint8_t *ab = c->abuf;
    tseg_t near[8];                                               // those by this column, kept for the next
    for (int i = 0; i < 8; i++) near[i].i = -1;
    int first = 0;
    for (int x = c->cx0; x < c->cx1; x++) {
        const int32_t px = x * 64 + 32;
        while (first < segs && xy[2 * first + 2] + R <= px) first++;
        int lo = c->cy1, hi = c->cy0;                             // the rows written
        for (int i = first; i < segs && xy[2 * i] - R < px; i++) {
            tseg_t *s = &near[i & 7];
            if (s->i != i) thin_seg(s, i, xy, R, top, bottom);
            if (!s->in) continue;
            const int32_t rx = px - s->ax;
            int32_t ya = s->ylo, yb = s->yhi;
            if (s->across) {
                const int32_t on = s->ay + (int32_t)(((int64_t)rx * s->slope) >> 14);
                if (on - s->across > ya) ya = on - s->across;
                if (on + s->across < yb) yb = on + s->across;
            }
            int y0 = (ya + 32) >> 6, y1 = ((yb - 33) >> 6) + 1;   // the centres between them
            if (y0 < c->cy0) y0 = c->cy0;
            if (y1 > c->cy1) y1 = c->cy1;
            if (y0 >= y1) continue;
            if (y0 < lo) lo = y0;
            if (y1 > hi) hi = y1;
            int32_t ry = y0 * 64 + 32 - s->ay;
            int32_t cross = rx * s->by - ry * s->bx, dot = rx * s->bx + ry * s->by;
            for (int y = y0; y < y1; y++, ry += 64, cross -= s->bx * 64, dot += s->by * 64) {
                uint32_t cov;
                if (dot > 0 && dot < s->l2) {                     // beside it
                    const uint32_t d = (uint32_t)(((uint64_t)(uint32_t)(cross < 0 ? -cross : cross) * s->inv) >> 26);
                    if (d >= reach) continue;
                    cov = reach - d;
                } else {                                          // past an end: its round cap
                    const int32_t ex = dot <= 0 ? rx : rx - s->bx, ey = dot <= 0 ? ry : ry - s->by, d2 = ex * ex + ey * ey;
                    if (d2 >= R2) continue;
                    cov = d2 <= in2 ? 4096 : reach - isqrt((uint32_t)d2 << 12);
                }
                amax(&ab[y - c->cy0], cov >= 4096 ? p->a8 : alpha_of(p, cov));
            }
        }
        if (lo >= hi) continue;
        uint8_t *q = at(c, x, lo);
        for (int y = lo; y < hi; y++, q += c->stride) {
            const uint32_t v = ab[y - c->cy0];
            if (!v) continue;
            ab[y - c->cy0] = 0;
            if (cut) { int a = x, b = x + 1; if (!clipx(c, y, &a, &b)) continue; }
            if (v >= 255) { q[0] = p->r; q[1] = p->g; q[2] = p->b; continue; }
            const uint32_t k = 255 - v;
            q[0] = shape_div255(p->r * v + q[0] * k);
            q[1] = shape_div255(p->g * v + q[1] * k);
            q[2] = shape_div255(p->b * v + q[2] * k);
        }
    }
}
/// It goes from left to right, and it's thin and near enough for thin().
static bool thin_can(const float *xy, int n, float w)
{
    if (n < 3 || !(w >= 1 && w <= THIN_W)) return false;
    for (int i = 0; i < n; i++) {
        const float x = xy[2 * i], y = xy[2 * i + 1];
        if (!(x > -THIN_AT && x < THIN_AT && y > -THIN_AT && y < THIN_AT)) return false;
        if (i && !(x >= xy[2 * i - 2] && x - xy[2 * i - 2] < THIN_SEG && fabsf(y - xy[2 * i - 1]) < THIN_SEG)) return false;
    }
    return true;
}
#endif

// ----- polygons: per row, 4 sample rows; each crosses the edges where gfx.c's test does (the same expression), so
// the samples inside are the same ones; counts per pixel go into abuf -----

static void poly(ctx_t *c, const float *xy, int n, const paint_t *p)
{
    if (n < 3 || !p->aq) return;
    float lo_x = 1e9f, lo_y = 1e9f, hi_x = -1e9f, hi_y = -1e9f;
    for (int i = 0; i < n; i++) {
        if (!okf(xy[2 * i]) || !okf(xy[2 * i + 1])) return;
        lo_x = fminf(lo_x, xy[2 * i]); hi_x = fmaxf(hi_x, xy[2 * i]);
        lo_y = fminf(lo_y, xy[2 * i + 1]); hi_y = fmaxf(hi_y, xy[2 * i + 1]);
    }
    int x0 = ifloor(lo_x), x1 = iceil(hi_x), y0 = ifloor(lo_y), y1 = iceil(hi_y);
    if (x0 < c->cx0) x0 = c->cx0;
    if (x1 > c->cx1 - 1) x1 = c->cx1 - 1;
    if (y0 < c->cy0) y0 = c->cy0;
    if (y1 > c->cy1 - 1) y1 = c->cy1 - 1;
    if (x0 > x1) return;
    uint8_t lut[17];
    for (int i = 0; i <= 16; i++) lut[i] = alpha_of(p, i * 256);
    float local[64], *xs = n <= 64 ? local : malloc(n * sizeof(float));
    if (!xs) return;
    uint8_t *ab = c->abuf;
    for (int y = y0; y <= y1; y++) {
        int rx0 = x0, rx1 = x1 + 1;
        if (!clipx(c, y, &rx0, &rx1)) continue;
        int lo = rx1, hi = rx0;         // what this row wrote
        for (int sy = 0; sy < 4; sy++) {
            float py = y + (sy + 0.5f) / 4;
            int m = 0;
            for (int i = 0, j = n - 1; i < n; j = i++) {
                float xi = xy[2 * i], yi = xy[2 * i + 1], xj = xy[2 * j], yj = xy[2 * j + 1];
                if ((yi > py) != (yj > py)) {
                    float v = (xj - xi) * (py - yi) / (yj - yi) + xi;
                    int k = m++;
                    while (k > 0 && xs[k - 1] > v) { xs[k] = xs[k - 1]; k--; }
                    xs[k] = v;
                }
            }
            // samples (j + ½)/4 in [xs[0], xs[1]), [xs[2], xs[3]), …
            for (int k = 0; k + 1 < m; k += 2) {
                int j0 = iceil(4 * xs[k] - 0.5f), j1 = iceil(4 * xs[k + 1] - 0.5f);
                if (j0 < 4 * rx0) j0 = 4 * rx0;
                if (j1 > 4 * rx1) j1 = 4 * rx1;
                if (j0 >= j1) continue;
                int a = j0 >> 2, b = (j1 - 1) >> 2;
                if (a < lo) lo = a;
                if (b + 1 > hi) hi = b + 1;
                if (a == b) { ab[a] += j1 - j0; continue; }
                ab[a] += 4 - (j0 & 3);
                for (int x = a + 1; x < b; x++) ab[x] += 4;
                ab[b] += ((j1 - 1) & 3) + 1;
            }
        }
        if (lo >= hi) continue;
        mark(c, y, lo, hi);
        uint8_t *q = at(c, lo, y);
        for (int x = lo; x < hi;) {
            uint32_t v = ab[x];
            if (v == 16 && lut[16] >= 255) {
                int e = x + 1;
                while (e < hi && ab[e] == 16) ab[e++] = 0;
                ab[x] = 0;
                fill_rgb(q, e - x, p->r, p->g, p->b);
                q += 3 * (e - x); x = e;
                continue;
            }
            if (v) {
                ab[x] = 0;
                uint32_t a = lut[v], k = 255 - a;
                if (a) {
                    q[0] = shape_div255(p->r * a + q[0] * k);
                    q[1] = shape_div255(p->g * a + q[1] * k);
                    q[2] = shape_div255(p->b * a + q[2] * k);
                }
            }
            x++; q += 3;
        }
    }
    if (xs != local) free(xs);
}

static void rect(ctx_t *c, int x, int y, int w, int h, const paint_t *p)
{
    int x1 = x + w, y1 = y + h;
    if (y < c->cy0) y = c->cy0;
    if (y1 > c->cy1) y1 = c->cy1;
    if (!p->a8) return;
    for (int j = y; j < y1; j++) {
        int a = x, b = x1;
        if (!clipx(c, j, &a, &b)) continue;
        mark(c, j, a, b);
        run_a(c, j, a, b, p, p->a8);
    }
}

// ----- public -----

#if GFX_BANDS
// Each call is recorded with everything it needs in panel pixels, and the box it draws in; drawing a band runs the same
// rasterisers as the frame buffer's build.
typedef struct { int16_t x, y, w, h; paint_t p; } rect_op;
typedef struct { float x, y, w, h, r; paint_t p; } rrect_op;
typedef struct { float cx, cy, rx, ry; paint_t p; } ell_op;
typedef struct { arc_t a; paint_t p; } arc_op;
typedef struct { paint_t p; float w; int n; float xy[]; } xy_op;

static void x_rect(const void *v) { const rect_op *o = v; ctx_t *c = begin(); rect(c, o->x, o->y, o->w, o->h, &o->p); }
static void x_rrect(const void *v) { const rrect_op *o = v; ctx_t *c = begin(); rrect(c, o->x, o->y, o->w, o->h, o->r, &o->p); }
static void x_ell(const void *v) { const ell_op *o = v; ctx_t *c = begin(); ellipse(c, o->cx, o->cy, o->rx, o->ry, &o->p); }
static void x_arc(const void *v) { const arc_op *o = v; ctx_t *c = begin(); arc_rows(c, &o->a, &o->p); }
static void x_stroke(const void *v) { const xy_op *o = v; ctx_t *c = begin(); stroke(c, o->xy, o->n, o->w, &o->p); }
static void x_poly(const void *v) { const xy_op *o = v; ctx_t *c = begin(); poly(c, o->xy, o->n, &o->p); }
static void x_thin(const void *v) { thin(begin(), v); }

static void r_rect(int x, int y, int w, int h, paint_t p)
{
    if (!p.a8 || w <= 0 || h <= 0) return;
    int x1 = x + w, y1 = y + h;                              // (kept in 16 bits)
    if (x < -16000) x = -16000;
    if (y < -16000) y = -16000;
    if (x1 > 16000) x1 = 16000;
    if (y1 > 16000) y1 = 16000;
    rect_op *o = dl_add(x_rect, sizeof *o, DL_SHAPE, x, y, x1, y1);
    if (!o) return;
    o->x = (int16_t)x; o->y = (int16_t)y; o->w = (int16_t)(x1 - x); o->h = (int16_t)(y1 - y); o->p = p;
    if (p.a8 == 255) dl_solid();
}
static void r_rrect(float x, float y, float w, float h, float r, paint_t p)
{
    if (!okf(x) || !okf(y) || !okf(w) || !okf(h) || !okf(r) || !(w > 0) || !(h > 0) || !p.aq) return;
    rrect_op *o = dl_add(x_rrect, sizeof *o, DL_SHAPE, ifloor(x), ifloor(y), iceil(x + w), iceil(y + h));
    if (!o) return;
    o->x = x; o->y = y; o->w = w; o->h = h; o->r = r; o->p = p;
    if (p.a8 == 255 && w > 40 && h > 40) dl_solid();
}
static void r_ell(float cx, float cy, float rx, float ry, paint_t p)
{
    if (!(rx > 0) || !(ry > 0) || !okf(cx) || !okf(cy) || !(rx <= MAXR) || !(ry <= MAXR) || !p.aq) return;
    ell_op *o = dl_add(x_ell, sizeof *o, DL_SHAPE, ifloor(cx - rx - 1), ifloor(cy - ry - 1), iceil(cx + rx + 1) + 1, iceil(cy + ry + 1) + 1);
    if (!o) return;
    o->cx = cx; o->cy = cy; o->rx = rx; o->ry = ry; o->p = p;
    if (p.a8 == 255 && rx > 30 && ry > 30) dl_solid();
}
static void r_arc(float cx, float cy, float r, float w, float a0, float a1, paint_t p)
{
    arc_t A;
    memset(&A, 0, sizeof A);
    if (!p.aq || !arc_prep(&A, cx, cy, r, w, a0, a1)) return;
    // its columns: the ends' caps, and the circle's sides when it sweeps past them
    float xa = cx - A.ro, xb = cx + A.ro;
    if (!A.full) {
        if (a1 < a0) { float t = a0; a0 = a1; a1 = t; }
        float la = fminf(A.p0x, A.p1x) - A.hw, lb = fmaxf(A.p0x, A.p1x) + A.hw;
        if (TAU * ceilf(a0 / TAU) > a1) xb = lb;                                 // (3 o'clock isn't in the sweep)
        if (TAU / 2 + TAU * ceilf((a0 - TAU / 2) / TAU) > a1) xa = la;           // (nor 9)
    }
    arc_op *o = dl_add(x_arc, sizeof *o, DL_SHAPE, ifloor(xa - 1.5f), A.y0, iceil(xb + 1.5f), A.y1 + 1);
    if (o) { o->a = A; o->p = p; }
}
static void r_xy(dl_fn fn, const float *xy, int n, float w, paint_t p)
{
    if (n < 2 || !p.aq) return;
    float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f, m = w / 2 + 1.5f;
    for (int i = 0; i < n; i++) {
        float x = xy[2 * i], y = xy[2 * i + 1];
        if (!okf(x) || !okf(y)) return;
        if (x < x0) x0 = x;
        if (x > x1) x1 = x;
        if (y < y0) y0 = y;
        if (y > y1) y1 = y;
    }
    xy_op *o = dl_add(fn, sizeof *o + sizeof(float) * 2 * n, DL_SHAPE, ifloor(x0 - m), ifloor(y0 - m), iceil(x1 + m) + 1, iceil(y1 + m) + 1);
    if (!o) return;
    o->p = p; o->w = w; o->n = n;
    memcpy(o->xy, xy, sizeof(float) * 2 * n);
}

static void r_thin(const float *xy, int n, float w, paint_t p)
{
    if (!p.aq) return;
    float y0 = xy[1], y1 = xy[1];
    for (int i = 1; i < n; i++) { const float y = xy[2 * i + 1]; if (y < y0) y0 = y; if (y > y1) y1 = y; }
    const float m = w / 2 + 1.5f;
    thin_op *o = dl_add(x_thin, sizeof *o + sizeof(int32_t) * 2 * n, DL_SHAPE, ifloor(xy[0] - m), ifloor(y0 - m), iceil(xy[2 * n - 2] + m) + 1, iceil(y1 + m) + 1);
    if (!o) return;
    o->p = p; o->hw = (int32_t)(w * 32 + 0.5f); o->n = n;
    for (int i = 0; i < 2 * n; i++) o->xy[i] = (int32_t)(xy[i] * 64 + (xy[i] < 0 ? -0.5f : 0.5f));
}

bool shape__covers(dl_fn fn, const void *v, int x0, int y0, int x1, int y1)
{
    if (fn == x_rect) return true;                           // (its box is all of it)
    if (fn == x_ell) {
        const ell_op *o = v;
        float dx = fmaxf(fabsf(x0 - o->cx), fabsf(x1 - o->cx)) / (o->rx - 1), dy = fmaxf(fabsf(y0 - o->cy), fabsf(y1 - o->cy)) / (o->ry - 1);
        return dx * dx + dy * dy < 1;
    }
    if (fn == x_rrect) {
        const rrect_op *o = v;
        if (x0 < o->x || y0 < o->y || x1 > o->x + o->w || y1 > o->y + o->h) return false;
        float r = fminf(o->r, fminf(o->w, o->h) / 2);
        bool rows = y0 >= o->y + r && y1 <= o->y + o->h - r, colsin = x0 >= o->x + r && x1 <= o->x + o->w - r;
        return rows || colsin;
    }
    return false;
}

void shape_fill_rect(int x, int y, int w, int h, shape_col col) { r_rect(x, y, w, h, paint_c(col)); }
void shape_fill_rrect(float x, float y, float w, float h, float r, shape_col col) { r_rrect(x, y, w, h, r, paint_c(col)); }
void shape_fill_circle(float cx, float cy, float r, shape_col col) { r_ell(cx, cy, r, r, paint_c(col)); }
void shape_fill_ellipse(float cx, float cy, float rx, float ry, shape_col col) { r_ell(cx, cy, rx, ry, paint_c(col)); }
void shape_arc(float cx, float cy, float r, float w, float a0, float a1, shape_col col) { r_arc(cx, cy, r, w, a0, a1, paint_c(col)); }
void shape_ring(float cx, float cy, float r, float w, shape_col col) { shape_arc(cx, cy, r, w, 0, TAU, col); }
static void r_stroke(const float *xy, int n, float w, paint_t p) { if (thin_can(xy, n, w)) r_thin(xy, n, w, p); else r_xy(x_stroke, xy, n, w, p); }
void shape_stroke(const float *xy, int n, float w, shape_col col) { r_stroke(xy, n, w, paint_c(col)); }
void shape_fill_poly(const float *xy, int n, shape_col col) { r_xy(x_poly, xy, n, 0, paint_c(col)); }
void shapes_fill_rect_f(int x, int y, int w, int h, fig_color_t col, float a) { r_rect(x, y, w, h, paint_f(col, a)); }
void shapes_fill_rrect_f(float x, float y, float w, float h, float r, fig_color_t col, float a) { r_rrect(x, y, w, h, r, paint_f(col, a)); }
void shapes_fill_ellipse_f(float cx, float cy, float rx, float ry, fig_color_t col, float a) { r_ell(cx, cy, rx, ry, paint_f(col, a)); }
void shapes_arc_f(float cx, float cy, float r, float w, float a0, float a1, fig_color_t col, float a) { r_arc(cx, cy, r, w, a0, a1, paint_f(col, a)); }
void shapes_stroke_f(const float *xy, int n, float w, fig_color_t col, float a) { r_stroke(xy, n, w, paint_f(col, a)); }
void shapes_fill_poly_f(const float *xy, int n, fig_color_t col, float a) { r_xy(x_poly, xy, n, 0, paint_f(col, a)); }
#else
void shape_fill_rect(int x, int y, int w, int h, shape_col col) { PROBE(1, x, y, w, h, COLC(col)); ctx_t *c = begin(); paint_t p = paint_c(col); rect(c, x, y, w, h, &p); end(c); }
void shape_fill_rrect(float x, float y, float w, float h, float r, shape_col col) { PROBE(2, x, y, w, h, r, COLC(col)); ctx_t *c = begin(); paint_t p = paint_c(col); rrect(c, x, y, w, h, r, &p); end(c); }
void shape_fill_circle(float cx, float cy, float r, shape_col col) { PROBE(3, cx, cy, r, COLC(col)); ctx_t *c = begin(); paint_t p = paint_c(col); ellipse(c, cx, cy, r, r, &p); end(c); }
void shape_fill_ellipse(float cx, float cy, float rx, float ry, shape_col col) { PROBE(4, cx, cy, rx, ry, COLC(col)); ctx_t *c = begin(); paint_t p = paint_c(col); ellipse(c, cx, cy, rx, ry, &p); end(c); }
void shape_arc(float cx, float cy, float r, float w, float a0, float a1, shape_col col) { PROBE(5, cx, cy, r, w, a0, a1, COLC(col)); ctx_t *c = begin(); paint_t p = paint_c(col); arc(c, cx, cy, r, w, a0, a1, &p); end(c); }
void shape_ring(float cx, float cy, float r, float w, shape_col col) { shape_arc(cx, cy, r, w, 0, TAU, col); }
void shape_stroke(const float *xy, int n, float w, shape_col col) { PROBE_XY(6, xy, n, (float)n, w, COLC(col)); ctx_t *c = begin(); paint_t p = paint_c(col); stroke(c, xy, n, w, &p); end(c); }
void shape_fill_poly(const float *xy, int n, shape_col col) { PROBE_XY(7, xy, n, (float)n, COLC(col)); ctx_t *c = begin(); paint_t p = paint_c(col); poly(c, xy, n, &p); end(c); }

void shapes_fill_rect_f(int x, int y, int w, int h, fig_color_t col, float a) { PROBE(11, x, y, w, h, COLF(col, a)); ctx_t *c = begin(); paint_t p = paint_f(col, a); rect(c, x, y, w, h, &p); end(c); }
void shapes_fill_rrect_f(float x, float y, float w, float h, float r, fig_color_t col, float a) { PROBE(12, x, y, w, h, r, COLF(col, a)); ctx_t *c = begin(); paint_t p = paint_f(col, a); rrect(c, x, y, w, h, r, &p); end(c); }
void shapes_fill_ellipse_f(float cx, float cy, float rx, float ry, fig_color_t col, float a) { PROBE(14, cx, cy, rx, ry, COLF(col, a)); ctx_t *c = begin(); paint_t p = paint_f(col, a); ellipse(c, cx, cy, rx, ry, &p); end(c); }
void shapes_arc_f(float cx, float cy, float r, float w, float a0, float a1, fig_color_t col, float a) { PROBE(15, cx, cy, r, w, a0, a1, COLF(col, a)); ctx_t *c = begin(); paint_t p = paint_f(col, a); arc(c, cx, cy, r, w, a0, a1, &p); end(c); }
void shapes_stroke_f(const float *xy, int n, float w, fig_color_t col, float a) { PROBE_XY(16, xy, n, (float)n, w, COLF(col, a)); ctx_t *c = begin(); paint_t p = paint_f(col, a); stroke(c, xy, n, w, &p); end(c); }
void shapes_fill_poly_f(const float *xy, int n, fig_color_t col, float a) { PROBE_XY(17, xy, n, (float)n, COLF(col, a)); ctx_t *c = begin(); paint_t p = paint_f(col, a); poly(c, xy, n, &p); end(c); }
#endif

// ----- on the board: timings, new against gfx.c's old float versions (shapes_ref.c), into a scratch frame -----

#if defined(ESP_PLATFORM) && !GFX_BANDS
#include <stdio.h>
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "shapes_ref.h"

typedef struct { const char *name; int kind; float v[7]; float a; } bcase_t;
enum { B_RRECT, B_CIRCLE, B_ELLIPSE, B_ARC, B_LINE, B_POLY31, B_TUBE, B_QUAD, B_STAR, B_RECT };

static void bench_xy(int kind, const float *v, float *xy, int *n)
{
    if (kind == B_POLY31) { *n = 31; for (int i = 0; i < 31; i++) { xy[2 * i] = 180 + i * 3.4f; xy[2 * i + 1] = 260 + 12 * sinf(i * 0.6f); } }
    else if (kind == B_TUBE) { *n = 9; for (int i = 0; i < 9; i++) { xy[2 * i] = 130 + i * 25; xy[2 * i + 1] = 240 + 30 * sinf(i * 0.8f); } }
    else if (kind == B_QUAD) {
        *n = 13;
        for (int i = 0; i <= 12; i++) {
            float t = i / 12.0f, u = 1 - t;
            xy[2 * i] = u * u * v[0] + 2 * u * t * v[2] + t * t * v[4];
            xy[2 * i + 1] = u * u * v[1] + 2 * u * t * v[3] + t * t * v[5];
        }
    } else if (kind == B_STAR) {
        *n = 10;
        for (int i = 0; i < 10; i++) { float t = i * 0.6283f, r = i & 1 ? v[0] * 0.45f : v[0]; xy[2 * i] = 233 + r * cosf(t); xy[2 * i + 1] = 233 + r * sinf(t); }
    }
}

static void bench_new(ctx_t *c, const bcase_t *b, const paint_t *p)
{
    float xy[64]; int n = 0;
    const float *v = b->v;
    switch (b->kind) {
    case B_RRECT: rrect(c, v[0], v[1], v[2], v[3], v[4], p); break;
    case B_CIRCLE: ellipse(c, v[0], v[1], v[2], v[2], p); break;
    case B_ELLIPSE: ellipse(c, v[0], v[1], v[2], v[3], p); break;
    case B_ARC: arc(c, v[0], v[1], v[2], v[3], v[4], v[5], p); break;
    case B_LINE: { float l[4] = { v[0], v[1], v[2], v[3] }; stroke(c, l, 2, v[4], p); break; }
    case B_POLY31: case B_TUBE: bench_xy(b->kind, v, xy, &n); stroke(c, xy, n, v[0], p); break;
    case B_QUAD: bench_xy(b->kind, v, xy, &n); stroke(c, xy, n, v[6], p); break;
    case B_STAR: bench_xy(b->kind, v, xy, &n); poly(c, xy, n, p); break;
    case B_RECT: rect(c, (int)v[0], (int)v[1], (int)v[2], (int)v[3], p); break;
    }
}

static void bench_ref(const bcase_t *b, fig_color_t col)
{
    float xy[64]; int n = 0;
    const float *v = b->v;
    switch (b->kind) {
    case B_RRECT: ref_fill_rrect(v[0], v[1], v[2], v[3], v[4], col, b->a); break;
    case B_CIRCLE: ref_fill_circle(v[0], v[1], v[2], col, b->a); break;
    case B_ELLIPSE: ref_fill_ellipse(v[0], v[1], v[2], v[3], col, b->a); break;
    case B_ARC: ref_arc(v[0], v[1], v[2], v[3], v[4], v[5], col, b->a); break;
    case B_LINE: ref_line(v[0], v[1], v[2], v[3], v[4], col, b->a); break;
    case B_POLY31: case B_TUBE: bench_xy(b->kind, v, xy, &n); ref_polyline(xy, n, v[0], col, b->a); break;
    case B_QUAD: ref_quad(v[0], v[1], v[2], v[3], v[4], v[5], v[6], col, b->a); break;
    case B_STAR: bench_xy(b->kind, v, xy, &n); ref_fill_poly(xy, n, col, b->a); break;
    case B_RECT: ref_fill_rect((int)v[0], (int)v[1], (int)v[2], (int)v[3], col, b->a); break;
    }
}

void shapes_bench(void)
{
    static const bcase_t cases[] = {
        { "card rrect 380x104 r52", B_RRECT, { 43, 180, 380, 104, 52 }, 1 },
        { "card rrect a0.6", B_RRECT, { 43, 180, 380, 104, 52 }, 0.6f },
        { "small rrect 60x40 r16", B_RRECT, { 200.3f, 200.6f, 60, 40, 16 }, 1 },
        { "bar rrect 272x6 r3", B_RRECT, { 97, 300, 272, 6, 3 }, 1 },
        { "circle r25", B_CIRCLE, { 233.3f, 233.7f, 25 }, 1 },
        { "circle r100", B_CIRCLE, { 233.3f, 233.7f, 100 }, 1 },
        { "circle r100 a0.5", B_CIRCLE, { 233.3f, 233.7f, 100 }, 0.5f },
        { "eye ellipse 9x14", B_ELLIPSE, { 200.4f, 150.2f, 9, 14 }, 1 },
        { "ellipse 120x60", B_ELLIPSE, { 233, 233, 120, 60 }, 1 },
        { "progress arc r226 w8 270deg", B_ARC, { 233, 233, 226, 8, -1.5708f, 3.1416f }, 1 },
        { "ring r226 w8", B_ARC, { 233, 233, 226, 8, 0, 6.2832f }, 1 },
        { "hold arc r200 w16 120deg", B_ARC, { 233, 233, 200, 16, 0.5236f, 2.618f }, 1 },
        { "scroll arc r222 w8 25deg", B_ARC, { 233, 233, 222, 8, -0.22f, 0.22f }, 1 },
        { "line w3.5", B_LINE, { 60.5f, 390.5f, 77.8f, 407.8f, 3.5f }, 1 },
        { "line w50", B_LINE, { 150, 150, 300, 330, 50 }, 1 },
        { "hairline w1", B_LINE, { 20, 100, 440, 160, 1 }, 1 },
        { "polyline 31pt w2.7", B_POLY31, { 2.7f }, 1 },
        { "polyline 9pt w50", B_TUBE, { 50 }, 1 },
        { "quad w3.6", B_QUAD, { 190, 200, 210, 185, 230, 200, 3.6f }, 1 },
        { "star poly r20", B_STAR, { 20 }, 1 },
        { "star poly r130", B_STAR, { 130 }, 1 },
        { "rect 200x100", B_RECT, { 100, 100, 200, 100 }, 1 },
    };
    uint8_t *buf = heap_caps_calloc(FIG_W * FIG_H, 3, MALLOC_CAP_SPIRAM);
    ctx_t *c = heap_caps_calloc(1, sizeof(ctx_t), MALLOC_CAP_8BIT);
    if (!buf || !c) { printf("@BENCH no memory\n"); heap_caps_free(buf); heap_caps_free(c); return; }
    c->fb = buf; c->cx1 = FIG_W; c->cy1 = FIG_H; c->touch = false;
    uint8_t *saved_ref = ref_fb;
    ref_fb = buf;
    fig_color_t col = fig_rgb(0.9f, 0.85f, 0.8f);
    printf("@BENCH %-28s %8s %10s %10s %8s %9s %9s\n", "primitive", "px", "new us", "old us", "speedup", "new ns/px", "old ns/px");
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        const bcase_t *b = &cases[i];
        paint_t p = paint_f(col, b->a);
        c->px = 0;
        bench_new(c, b, &p);                          // warm, and the pixel count
        uint32_t px = c->px ? c->px : 1;
        int n = 0;
        int64_t t0 = esp_timer_get_time(), t1;
        do { bench_new(c, b, &p); n++; t1 = esp_timer_get_time(); } while (t1 - t0 < 40000 && n < 2000);
        double tn = (double)(t1 - t0) / n;
        int m = 0;
        t0 = esp_timer_get_time();
        do { bench_ref(b, col); m++; t1 = esp_timer_get_time(); } while (t1 - t0 < 80000 && m < 200);
        double tr = (double)(t1 - t0) / m;
        printf("@BENCH %-28s %8lu %10.1f %10.1f %7.1fx %9.1f %9.1f\n", b->name, (unsigned long)px, tn, tr, tr / tn, tn * 1000 / px, tr * 1000 / px);
        vTaskDelay(1);
    }
    ref_fb = saved_ref;
    heap_caps_free(buf);
    heap_caps_free(c);
    printf("@BENCH done (px = pixels the new code wrote; both timed into the same PSRAM frame)\n");
}
#endif

// ----- the EdgeButton outline (Compose EdgeButtonShape, as the prototype's edgePath(h)) -----

typedef struct { float cr, ccx, ccy, tpy, rx, ry, ecy; } edge_geo_t;

static edge_geo_t edge_geo(float h, float bp)
{
    const float xsH = 92, C = FIG_REF_C;            // (the 466 reference space: the bowl's geometry is laid out there)
    float fade = 1 - h / xsH;
    if (fade < 0) fade = 0;
    float eh = (116 + (h - xsH) * 1.42f) * (1 - fade) + h * fade;   // the ellipse's height
    float sr = C - bp, ecy = h - eh / 2, ry = eh / 2, rx = fsqrt(ry * sr);
    if (rx > sr) rx = sr;
    float a = fade * 1.5707963f, ca = cosf(a), sa = sinf(a);
    float tpx = C + rx * ca, tpy = ecy + ry * sa;
    float tgx = rx * sa, tgy = -ry * ca, n = fsqrt(tgx * tgx + tgy * tgy);
    if (n > 0) { tgx /= n; tgy /= n; }
    float cr = tpy / (1 + tgx);
    return (edge_geo_t){ cr, tpx + tgy * cr, tpy - tgx * cr, tpy, rx, ry, ecy };
}

// the right edge of the outline at yy below its top (−1: no outline on that line)
static float edge_right(const edge_geo_t *g, float yy, float h)
{
    if (yy < 0 || yy > h) return -1;
    if (yy <= g->tpy) { float d = yy - g->ccy, q = g->cr * g->cr - d * d; return g->ccx + fsqrt(q > 0 ? q : 0); }
    float u = (yy - g->ecy) / g->ry, q = 1 - u * u;
    return FIG_REF_C + g->rx * fsqrt(q > 0 ? q : 0);
}

#if FIG_GLASS_CORNER
/// On a square glass the EdgeButton is a bar along its bottom edge, its corners concentric with the glass's; it keeps to the
/// width of the bowl on a round one, which is what screens leave free. Revealed (h below its small size) it narrows.
static void edge_bar(float h, float bp, float *x, float *y, float *w, float *r)
{
    const float full = 300, t = h < FIG_EDGE_ACTION_H ? h / FIG_EDGE_ACTION_H : 1;
    *w = full * (0.62f + 0.38f * t);
    *x = FIG_REF_C - *w / 2;
    *y = FIG_REF_H - bp - h;
    *r = fminf(h / 2, FIG_GLASS_CORNER - bp);
}
#endif

void shape_fill_edge_dx(float h, float bp, int dx, shape_col col) { shape_fill_edge_xf(h, bp, 1, (float)dx, 0, col); }
#if GFX_BANDS
typedef struct { float h, bp, k, tx, ty; shape_col col; } edge_op;
static void edge_xf(float h, float bp, float k, float tx, float ty, shape_col col);
static void x_edge(const void *v) { const edge_op *o = v; edge_xf(o->h, o->bp, o->k, o->tx, o->ty, o->col); }
void shape_fill_edge_xf(float h, float bp, float k, float tx, float ty, shape_col col)
{
    if (h < 0.5f || !col.a || !(k > 0.01f) || !okf(tx) || !okf(ty)) return;
#if FIG_GLASS_CORNER
    float bx, by, bw, br;
    edge_bar(h, bp, &bx, &by, &bw, &br);
    r_rrect(gfx_px(FIG_REF_C + tx + (bx - FIG_REF_C) * k), gfx_px(FIG_REF_C + ty + (by - FIG_REF_C) * k), bw * k * FIG_REF_K, h * k * FIG_REF_K,
            br * k * FIG_REF_K, paint_c(col));
    return;
#endif
    edge_geo_t g = edge_geo(h, bp);
    const float C = FIG_REF_C, kp = k * FIG_REF_K, cx = FIG_CX + gfx_px(tx), cy = FIG_CY + gfx_px(ty);
    float hw = fmaxf(g.rx, g.ccx + g.cr - C) * kp + 1;
    edge_op *o = dl_add(x_edge, sizeof *o, DL_SHAPE, ifloor(cx - hw), ifloor(cy + (FIG_REF_H - bp - h - C) * kp), iceil(cx + hw) + 1, iceil(cy + (FIG_REF_H - bp - C) * kp) + 1);
    if (o) { o->h = h; o->bp = bp; o->k = k; o->tx = tx; o->ty = ty; o->col = col; }
}
#endif

// One pixel's share [0, 256] of the sub-row span [l, r) (both in 1/256 px).
static inline uint32_t span_share(int32_t x8, int32_t l, int32_t r)
{
    int32_t a = l > x8 ? l : x8, b = r < x8 + 256 ? r : x8 + 256;
    return b > a ? (uint32_t)(b - a) : 0;
}

#if GFX_BANDS
static void edge_xf(float h, float bp, float k, float tx, float ty, shape_col col)
#else
void shape_fill_edge_xf(float h, float bp, float k, float tx, float ty, shape_col col)
#endif
{
    if (h < 0.5f || !col.a || !(k > 0.01f) || !okf(tx) || !okf(ty)) return;
    { const float v[9] = { h, bp, COLC(col), k, tx, ty }; gfx_hash_f(123, v, 9); }
    if (gfx_probing()) return;
    ctx_t *c = begin();
    paint_t p = paint_c(col);
    edge_geo_t g = edge_geo(h, bp);
    // the bowl is laid out in the reference space (C, FIG_REF_H) and drawn on the panel (Cs): the transform's k and offsets
    // taken to panel pixels (the identity on the 466 board, where Cs is C)
#if GFX_SCALED
    k *= FIG_REF_K; tx = gfx_px(tx); ty = gfx_px(ty);
    const float Cs = FIG_CX;
#else
    const float Cs = FIG_REF_C;
#endif
    const float C = FIG_REF_C, top = FIG_REF_H - bp - h, cx = Cs + tx, ik = 1 / k;
    // the bowl's rows on the screen: its local rows [top, FIG_REF_H − bp) through the transform
    float sy0 = Cs + ty + (top - C) * k, sy1 = Cs + ty + (FIG_REF_H - bp - C) * k;
    int y0 = ifloor(sy0), y1 = iceil(sy1);
    if (y0 < c->cy0) y0 = c->cy0;
    if (y1 > c->cy1) y1 = c->cy1;
    for (int y = y0; y < y1; y++) {
        // four sub-rows: each one's span [l, r) on the screen in 1/256 px, from the local outline at that height
        int32_t L[4], R[4], lmin = 1 << 30, lmax = -(1 << 30), rmin = 1 << 30, rmax = -(1 << 30);
        int nv = 0;
        for (int s = 0; s < 4; s++) {
            float ly = C + (y + 0.125f + 0.25f * s - Cs - ty) * ik;         // the sub-row's local y
            float e = edge_right(&g, ly - top, h);
            if (e < C) { L[s] = R[s] = 0; continue; }
            float hw = (e - C) * k;
            L[s] = (int32_t)((cx - hw) * 256); R[s] = (int32_t)((cx + hw) * 256);
            if (R[s] <= L[s]) { L[s] = R[s] = 0; continue; }
            nv++;
            if (L[s] < lmin) lmin = L[s];
            if (L[s] > lmax) lmax = L[s];
            if (R[s] < rmin) rmin = R[s];
            if (R[s] > rmax) rmax = R[s];
        }
        if (!nv) continue;
        // inside every valid sub-row: one span at the row's coverage (nv/4); the rest pixel by pixel
        int in0 = (lmax + 255) >> 8, in1 = rmin >> 8;
        if (in0 < in1) span_cov(c, y, in0, in1, &p, (uint32_t)nv * 1024u);
        else in0 = in1 = (lmin >> 8);
        int e0 = lmin >> 8, e1 = (rmax + 255) >> 8;
        if (e0 < c->cx0) e0 = c->cx0;
        if (e1 > c->cx1) e1 = c->cx1;
        for (int x = e0; x < e1; x++) {
            if (x >= in0 && x < in1) { x = in1 - 1; continue; }
            uint32_t cov = 0;
            int32_t x8 = x * 256;
            for (int s = 0; s < 4; s++) if (R[s] > L[s]) cov += span_share(x8, L[s], R[s]);
            if (!cov) continue;
            uint32_t a = alpha_of(&p, cov * 4);
            int xa = x, xb = x + 1;
            if (!a || !clipx(c, y, &xa, &xb)) continue;
            mark(c, y, xa, xb);
            shape_blend_px(at(c, xa, y), p.r, p.g, p.b, a);
        }
    }
    end(c);
}
#if GFX_SCALED
// the callback answers in reference px: asked at the panel row's reference y, its span taken to panel px
typedef struct { shape_rows_fn rows; void *ctx; } rows_ref_t;
static bool rows_ref(void *vctx, float y, float *x0, float *x1)
{
    rows_ref_t *r = vctx;
    if (!r->rows(r->ctx, gfx_ref(y), x0, x1)) return false;
    *x0 = gfx_px(*x0); *x1 = gfx_px(*x1);
    // a seam the caller put on a whole panel pixel (two spans side by side) lands on it exactly, whatever the rounding
    float q0 = roundf(*x0), q1 = roundf(*x1);
    if (fabsf(*x0 - q0) < 1e-3f) *x0 = q0;
    if (fabsf(*x1 - q1) < 1e-3f) *x1 = q1;
    return true;
}
#endif
#if GFX_BANDS
typedef struct { shape_rows_fn rows; float y0, y1; paint_t p; uint32_t pad; } rows_op;      // (the caller's struct follows, aligned)
static void rows_fill(float y0f, float y1f, shape_rows_fn rows, void *ctx, const paint_t *q);
static void x_rows(const void *v)
{
    const rows_op *o = v;
    rows_fill(o->y0, o->y1, o->rows, (void *)(uintptr_t)((const uint8_t *)v + sizeof *o), &o->p);
}
void shape_fill_rows_n(float y0, float y1, float x0, float x1, shape_rows_fn rows, const void *ctx, size_t size, fig_color_t col, float a)
{
    if (a <= 0 || !okf(y0) || !okf(y1) || !okf(x0) || !okf(x1)) return;
    paint_t p = paint_f(col, a);
    if (!p.aq) return;
    rows_op *o = dl_add(x_rows, sizeof *o + size, DL_SHAPE, ifloor(gfx_px(x0)) - 1, ifloor(gfx_px(y0)), iceil(gfx_px(x1)) + 2, iceil(gfx_px(y1)));
    if (!o) return;
    o->rows = rows; o->y0 = y0; o->y1 = y1; o->p = p;
    memcpy((uint8_t *)o + sizeof *o, ctx, size);
}
static void rows_fill(float y0f, float y1f, shape_rows_fn rows, void *ctx, const paint_t *q)
{
#else
void shape_fill_rows_n(float y0, float y1, float x0, float x1, shape_rows_fn rows, const void *ctx, size_t size, fig_color_t col, float a)
{
    shape_fill_rows(y0, y1, rows, (void *)(uintptr_t)ctx, col, a);
}
void shape_fill_rows(float y0f, float y1f, shape_rows_fn rows, void *ctx, fig_color_t col, float a)
{
    if (a <= 0 || !okf(y0f) || !okf(y1f)) return;
#endif
#if GFX_SCALED
    rows_ref_t rr = { rows, ctx };
    rows = rows_ref; ctx = &rr;
    y0f = gfx_px(y0f); y1f = gfx_px(y1f);
#endif
    ctx_t *c = begin();
#if GFX_BANDS
    const paint_t p = *q;
#else
    paint_t p = paint_f(col, a);
#endif
    int y0 = ifloor(y0f), y1 = iceil(y1f);
    if (y0 < c->cy0) y0 = c->cy0;
    if (y1 > c->cy1) y1 = c->cy1;
    for (int y = y0; y < y1; y++) {
        int32_t L[4], R[4], lmin = 1 << 30, lmax = -(1 << 30), rmin = 1 << 30, rmax = -(1 << 30);
        int nv = 0;
        for (int s = 0; s < 4; s++) {
            float l, r;
            L[s] = R[s] = 0;
            if (!rows(ctx, y + 0.125f + 0.25f * s, &l, &r) || !(r > l)) continue;
            L[s] = (int32_t)(l * 256); R[s] = (int32_t)(r * 256);
            if (R[s] <= L[s]) { L[s] = R[s] = 0; continue; }
            nv++;
            if (L[s] < lmin) lmin = L[s];
            if (L[s] > lmax) lmax = L[s];
            if (R[s] < rmin) rmin = R[s];
            if (R[s] > rmax) rmax = R[s];
        }
        if (!nv) continue;
        int in0 = (lmax + 255) >> 8, in1 = rmin >> 8;
        if (in0 < in1) span_cov(c, y, in0, in1, &p, (uint32_t)nv * 1024u);
        else in0 = in1 = (lmin >> 8);
        int e0 = lmin >> 8, e1 = (rmax + 255) >> 8;
        if (e0 < c->cx0) e0 = c->cx0;
        if (e1 > c->cx1) e1 = c->cx1;
        for (int x = e0; x < e1; x++) {
            if (x >= in0 && x < in1) { x = in1 - 1; continue; }
            uint32_t cov = 0;
            int32_t x8 = x * 256;
            for (int s = 0; s < 4; s++) if (R[s] > L[s]) cov += span_share(x8, L[s], R[s]);
            if (!cov) continue;
            uint32_t al = alpha_of(&p, cov * 4);
            int xa = x, xb = x + 1;
            if (!al || !clipx(c, y, &xa, &xb)) continue;
            mark(c, y, xa, xb);
            shape_blend_px(at(c, xa, y), p.r, p.g, p.b, al);
        }
    }
    end(c);
}

#if !GFX_BANDS                          // (the untransformed bowl: nothing in the OS draws it any more)
void shape_fill_edge(float h, float bp, shape_col col, int16_t *clip_x0, int16_t *clip_x1)
{
    if (h < 0.5f || !col.a) return;
    { const float v[6] = { h, bp, COLC(col) }; gfx_hash_f(122, v, 6); }
    const int dx = 0;
    const bool probe = gfx_probing();
    if (probe && !clip_x0) return;
    ctx_t *c = begin();
    paint_t p = paint_c(col);
    edge_geo_t g = edge_geo(h, bp);
    float top = FIG_H - bp - h;
    int y0 = ifloor(top), y1 = iceil(FIG_H - bp);
    // the content's clip rows over every row asked for (a retained frame's clip mustn't change them: they're hashed)
    if (y0 < (clip_x0 ? rq_y0 : c->cy0)) y0 = clip_x0 ? rq_y0 : c->cy0;
    if (y1 > (clip_x0 ? rq_y1 : c->cy1)) y1 = clip_x0 ? rq_y1 : c->cy1;
    if (clip_x0) for (int y = 0; y < FIG_H; y++) clip_x0[y] = clip_x1[y] = 0;
    for (int y = y0; y < y1; y++) {
        // four sub-rows: their right edges in 1/256 px (the left is the mirror image)
        int32_t r[4], rmin = 1 << 30, rmax = -(1 << 30), nv = 0;
        for (int k = 0; k < 4; k++) {
            float e = edge_right(&g, y + 0.125f + 0.25f * k - top, h);
            r[k] = e < FIG_W / 2.0f ? -1 : (int32_t)(e * 256);
            if (r[k] >= 0) { nv++; if (r[k] < rmin) rmin = r[k]; if (r[k] > rmax) rmax = r[k]; }
        }
        if (clip_x0) {
            float e = edge_right(&g, y + 0.5f - top, h);
            int xr = e < FIG_W / 2.0f ? FIG_W / 2 : (int)e;
            clip_x0[y] = (int16_t)(FIG_W - xr); clip_x1[y] = (int16_t)xr;
        }
        if (!nv || probe || y < c->cy0 || y >= c->cy1) continue;
        // the inside of every sub-row: one span at the row's coverage (nv/4)
        int in1 = rmin >> 8, in0 = FIG_W - in1;     // [in0, in1) is inside all valid sub-rows
        if (in0 < in1) span_cov(c, y, in0 + dx, in1 + dx, &p, nv * 1024u);
        // the edges, both sides: each pixel's share of each sub-row
        int e0 = rmin >> 8, e1 = (rmax + 255) >> 8;
        for (int x = e0; x < e1; x++) {
            uint32_t cov = 0;
            int32_t x8 = x << 8;
            for (int k = 0; k < 4; k++) {
                if (r[k] < 0) continue;
                int32_t o = r[k] - x8;
                cov += o <= 0 ? 0 : o >= 256 ? 256 : o;
            }
            if (!cov) continue;
            cov *= 4;                                   // 0…4096
            uint32_t a = alpha_of(&p, cov);
            int xs[2] = { x + dx, FIG_W - 1 - x + dx };
            for (int s = 0; s < 2; s++) {
                int xa = xs[s], xb = xa + 1;
                if (!clipx(c, y, &xa, &xb)) continue;
                mark(c, y, xa, xb);
                uint8_t *q = at(c, xa, y);
                shape_blend_px(q, p.r, p.g, p.b, a);
            }
        }
    }
    end(c);
}

#endif

bool shape_edge_contains(float h, float bp, float pad, float x, float y)
{
    if (h < 1) return false;
#if FIG_GLASS_CORNER
    float bx, by, bw, br;
    edge_bar(h, bp, &bx, &by, &bw, &br);
    return y >= by - pad && y <= FIG_REF_H && x >= bx - pad && x <= bx + bw + pad;
#endif
    edge_geo_t g = edge_geo(h, bp);
    float top = FIG_REF_H - bp - h, yy = y - top;            // (reference px, as the touch)
    if (yy < -pad || y > FIG_REF_H) return false;
    // the outline's half width at that height (its rounded top corners and narrowing bowl counted from the corner's
    // full width down to three quarters of the way: the finger is wider than the glass left below that), grown by pad
    float lo = g.cr < h * 0.5f ? g.cr : h * 0.5f, ye = yy < lo ? lo : yy > h * 0.75f ? h * 0.75f : yy;
    float e = edge_right(&g, ye, h);
    if (e < FIG_REF_C) return false;
    float d = x - FIG_REF_C;
    return (d < 0 ? -d : d) <= e - FIG_REF_C + pad;
}
