#include "fig_os.h"
#include "text.h"
#include "glyphs.h"
#include "esp_timer.h"

#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"

// stb_truetype allocates only while it rasterises (outline points, edges, the active-edge list). That goes to a
// scratch arena reset before each glyph; anything bigger than the arena falls back to the PSRAM heap.
static void *scratch_alloc(size_t n);
static void scratch_free(void *p);
#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_malloc(x, u) ((void)(u), scratch_alloc(x))
#define STBTT_free(x, u) ((void)(u), scratch_free(x))
#if GFX_BANDS
#define STBTT_HHEAP_COUNT 32              // active edges to a piece: a glyph has a dozen at once (2000 are 56 KB)
#endif
#include "third_party/stb_truetype.h"

#define PSRAM (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)

// Coverage gamma, applied once when a glyph is rasterised: cov' = 255 · (cov / 255)^(1 / TEXT_GAMMA).
// The frame blends in sRGB values, so a half-covered pixel of white on black comes out at 128, which the eye reads as
// much darker than half (linear-light blending would give ~188): stems look thin and light. 1.6 (cov' = cov^0.625)
// puts a half-covered pixel at ~165, between the two: stems keep their weight without the bloat of full correction
// (2.2) on small sizes. Tuned for light text on black (Wear is dark only); dark text on light would come out bold.
// To be judged on the panel (PLAN risk 4), not in screenshots.
#define TEXT_GAMMA 1.6f

static const char *TAG = "text";

// ----- fonts -----

typedef struct {
    stbtt_fontinfo info;
    bool ok;
    int ascent, descent, upem;        // font units (descent positive)
    int cap;                          // cap height: the top of 'H' (font units)
    uint32_t ckrn;                    // offset of the class-kerning table in the font data, 0 if none
#if !GFX_BANDS
    uint16_t lgi[256];                // glyph index of each Latin-1 codepoint (0xFFFF: not looked up yet)
#endif
} font_t;

#if GFX_BANDS
static font_t *fontp[TF_COUNT];       // each opened when it's first used (180 bytes of internal RAM)
#else
static font_t *fonts;                 // TF_COUNT of them, in PSRAM
#endif
static uint8_t *gamma_lut;            // 256 entries, in PSRAM
static uint8_t *scratch;              // the rasteriser's arena
static size_t scratch_used;
#define SCRATCH_BYTES (48 * 1024)

static void *scratch_alloc(size_t n)
{
    n = (n + 7) & ~(size_t)7;
    if (scratch && scratch_used + n <= SCRATCH_BYTES) {
        void *p = scratch + scratch_used;
        scratch_used += n;
        return p;
    }
    return heap_caps_malloc(n, PSRAM);
}

static void scratch_free(void *p)
{
    if (p && !(scratch && (uint8_t *)p >= scratch && (uint8_t *)p < scratch + SCRATCH_BYTES)) heap_caps_free(p);
}

static void glyphs_init(void);
static bool layers_init(void);

static bool ready;

static bool font_load(font_t *f, int i)
{
    const uint8_t *d = text_fonts[i].data;
    f->ok = stbtt_InitFont(&f->info, d, stbtt_GetFontOffsetForIndex(d, 0)) != 0;
    if (!f->ok) { ESP_LOGE(TAG, "font %s didn't load", text_fonts[i].name); return false; }
    int a, de, g;
    stbtt_GetFontVMetrics(&f->info, &a, &de, &g);
    f->ascent = a; f->descent = -de;
    int bx0, by0, bx1, by1;
    f->cap = stbtt_GetCodepointBox(&f->info, 'H', &bx0, &by0, &bx1, &by1) ? by1 : a * 7 / 10;
    f->upem = ttUSHORT(f->info.data + f->info.head + 18);
    f->ckrn = stbtt__find_table(f->info.data, f->info.fontstart, "CKRN");
    if (f->ckrn && ttUSHORT(f->info.data + f->ckrn) != 1) f->ckrn = 0;
#if !GFX_BANDS
    memset(f->lgi, 0xFF, sizeof f->lgi);
#endif
    return true;
}

#if GFX_BANDS
static font_t *font_of(int id)
{
    if ((unsigned)id >= TF_COUNT) return NULL;
    if (!fontp[id]) {
        font_t *f = heap_caps_calloc(1, sizeof *f, MALLOC_CAP_8BIT);
        if (!f) return NULL;
        font_load(f, id);
        fontp[id] = f;
    }
    return fontp[id]->ok ? fontp[id] : NULL;
}
static void init(void)
{
    if (ready) return;
    ready = true;
    gamma_lut = heap_caps_malloc(256, MALLOC_CAP_8BIT);
    if (!gamma_lut) { ESP_LOGE(TAG, "no memory for the fonts"); return; }
    for (int i = 0; i < 256; i++) gamma_lut[i] = (uint8_t)lroundf(255.0f * powf(i / 255.0f, 1.0f / TEXT_GAMMA));
    glyphs_init();
    layers_init();
}
#else
static void init(void)
{
    if (ready) return;
    ready = true;
    fonts = heap_caps_calloc(TF_COUNT, sizeof(font_t), PSRAM);
    scratch = heap_caps_malloc(SCRATCH_BYTES, PSRAM);
    gamma_lut = heap_caps_malloc(256, PSRAM);
    if (!fonts || !scratch || !gamma_lut) { ESP_LOGE(TAG, "no memory for the fonts"); return; }
    for (int i = 0; i < TF_COUNT; i++) font_load(&fonts[i], i);
    for (int i = 0; i < 256; i++) gamma_lut[i] = (uint8_t)lroundf(255.0f * powf(i / 255.0f, 1.0f / TEXT_GAMMA));
    glyphs_init();
    layers_init();
}

static inline font_t *font_of(int id) { return (unsigned)id < TF_COUNT && fonts && fonts[id].ok ? &fonts[id] : NULL; }
#endif

static int glyph_index(font_t *f, uint32_t cp)
{
#if !GFX_BANDS
    if (cp < 256) {
        if (f->lgi[cp] == 0xFFFF) f->lgi[cp] = (uint16_t)stbtt_FindGlyphIndex(&f->info, (int)cp);
        return f->lgi[cp];
    }
#endif
    return stbtt_FindGlyphIndex(&f->info, (int)cp);
}

// Kerning between two glyphs of one font, in font units.
static int kern(font_t *f, int g1, int g2)
{
    if (!f->ckrn) return f->info.kern || f->info.gpos ? stbtt_GetGlyphKernAdvance(&f->info, g1, g2) : 0;
    uint8_t *t = f->info.data + f->ckrn;
    int n = ttUSHORT(t + 2), R = ttUSHORT(t + 6), shift = t[8];
    if (g1 >= n || g2 >= n) return 0;
    int l = t[10 + g1], r = t[10 + n + g2];
    if (!l || !r) return 0;
    return (int)(int8_t)t[10 + 2 * n + l * R + r] * (1 << shift);
}

// A size in quarter pixels, so sizes that animate don't make a new set of glyphs for every frame.
static inline int size_q(float px) { int q = (int)lroundf(px * 4); return q < 1 ? 1 : q > 4095 ? 4095 : q; }
static inline float em_scale(font_t *f, int q) { return (q / 4.0f) / f->upem; }

// ----- UTF-8 -----

/// The next codepoint of s (stopping at end or a NUL); malformed bytes come out as U+FFFD, one at a time.
static const char *utf8_next(const char *s, const char *end, uint32_t *cp)
{
    const uint8_t *p = (const uint8_t *)s, *e = (const uint8_t *)end;
    uint32_t c = *p++;
    int more = c < 0x80 ? 0 : c >= 0xF0 && c < 0xF5 ? 3 : c >= 0xE0 ? 2 : c >= 0xC2 && c < 0xE0 ? 1 : -1;
    if (more < 0) { *cp = 0xFFFD; return (const char *)p; }
    c &= more == 3 ? 0x07 : more == 2 ? 0x0F : more == 1 ? 0x1F : 0x7F;
    for (int i = 0; i < more; i++) {
        if (p >= e || (*p & 0xC0) != 0x80) { *cp = 0xFFFD; return (const char *)p; }
        c = (c << 6) | (*p++ & 0x3F);
    }
    if ((more == 2 && c < 0x800) || (more == 3 && (c < 0x10000 || c > 0x10FFFF)) || (c >= 0xD800 && c < 0xE000))
        c = 0xFFFD;
    *cp = c;
    return (const char *)p;
}

static inline const char *end_of(const char *s, int n) { return n < 0 ? s + strlen(s) : s + strnlen(s, (size_t)n); }

volatile int64_t text_raster_us; volatile int text_raster_n;   // rasterising glyphs (gfx logs slow frames with it)

#if GFX_BANDS
// ----- glyphs: kept in flash (glyphs.h) -----

static void glyphs_init(void)
{
    uint32_t id = 2166136261u;                     // which fonts these are: each one's checksum
    for (int i = 0; i < TF_COUNT; i++) {
        const uint8_t *d = text_fonts[i].data;
        id = dl_hash(id, d + stbtt__find_table((uint8_t *)(uintptr_t)d, stbtt_GetFontOffsetForIndex(d, 0), "head") + 8, 4);
    }
    glyphs_open(id);
}

/// A glyph at this size (¼ px) and quarter-pixel position: from the store, or rasterised into it. 0: nothing to draw.
#define STRIP 4096
static gref_t glyph_ref(int fid, int gi, int q, int phase)
{
    const uint64_t key = GKEY(fid, q, phase, gi);
    gref_t r = glyphs_find(key);
    if (r != GREF_NONE) return r;
    font_t *f = font_of(fid);
    if (!f || !gamma_lut) return 0;
    float sc = em_scale(f, q), sx = phase / 4.0f;
    int x0, y0, x1, y1;
    stbtt_GetGlyphBitmapBoxSubpixel(&f->info, gi, sc, sc, sx, 0, &x0, &y0, &x1, &y1);
    int w = x1 - x0, h = y1 - y0;
    if (w <= 0 || h <= 0) w = h = 0;
    if (!glyphs_new(key, w, h, x0, y0)) return 0;
    if (w && w <= GLYPH_MAX_W) {
        // drawn a strip at a time: a numeral of the face whole would take 15 KB
        const int rows = h * w <= STRIP ? h : STRIP / w;
        uint8_t *bm = heap_caps_malloc((size_t)w * rows, MALLOC_CAP_8BIT);
        stbtt_vertex *v = NULL;
        int nv = bm ? stbtt_GetGlyphShape(&f->info, gi, &v) : 0;
        int64_t t0 = esp_timer_get_time();
        for (int y = 0; bm && y < h; y += rows) {
            stbtt__bitmap b = { w, h - y < rows ? h - y : rows, w, bm };
            memset(bm, 0, (size_t)w * rows);
            const int down = y && y0 + y == 0;     // (stb takes a bitmap at row 0 for a whole glyph: this strip isn't one)
            stbtt_Rasterize(&b, 0.35f, v, nv, sc, sc, sx, down, x0, y0 + y + down, 1, f->info.userdata);
            for (int i = 0; i < w * b.h; i++) bm[i] = gamma_lut[bm[i]];
            glyphs_rows(bm, b.h);
        }
        if (v) stbtt_FreeShape(&f->info, v);
        heap_caps_free(bm);
        text_raster_us += esp_timer_get_time() - t0; text_raster_n++;
    }
    r = glyphs_done();
    return r == GREF_NONE ? 0 : r;
}
#else
// ----- glyph cache: open addressing, bitmaps in a two-half arena -----
//
// A glyph's bitmap goes into the newer half of the arena. When that half is full, the older half's glyphs are
// dropped (the table rebuilt without them), the older half becomes the newer one and fills again. A glyph found in
// the older half is copied into the newer (if it fits), so glyphs in use survive a flip. No malloc or free per glyph,
// no fragmentation; the cost of a flip is re-rasterising what hasn't been used since the one before.
//
// Key (64 bits): font id (8) | size in ¼ px (12) | horizontal position in ¼ px (2) | glyph index (16) | valid bit.
// The old cache packed (codepoint, font, size) into 32 bits with 2 bits for the font, so a fifth font aliased the
// first; glyph indices (not codepoints) also keep the tabular figures and the fallback font apart.

typedef struct {
    uint64_t key;
    uint8_t *bm;
    int16_t w, h, ox, oy;
    uint8_t half;
} gslot_t;

#define GSLOTS 2048                   // a power of two; rebuilt (as a flip) past 3/4 full
#define GPROBE 32
#define ARENA_HALF (192 * 1024)

static gslot_t *gtab, *gtab2;         // the table, and a spare for rebuilding it
static uint8_t *arena[2];
static size_t arena_used;             // in the newer half
static int newer, gcount;
static text_stats_t st_counts;

static void glyphs_init(void)
{
    gtab = heap_caps_calloc(GSLOTS, sizeof(gslot_t), PSRAM);
    gtab2 = heap_caps_calloc(GSLOTS, sizeof(gslot_t), PSRAM);
    arena[0] = heap_caps_malloc(ARENA_HALF, PSRAM);
    arena[1] = heap_caps_malloc(ARENA_HALF, PSRAM);
    if (!gtab || !gtab2 || !arena[0] || !arena[1]) ESP_LOGE(TAG, "no memory for the glyph cache");
}

static inline uint32_t mix(uint64_t k)
{
    k ^= k >> 33; k *= 0xff51afd7ed558ccdULL; k ^= k >> 33; k *= 0xc4ceb9fe1a85ec53ULL; k ^= k >> 33;
    return (uint32_t)k;
}

static gslot_t *slot_for(gslot_t *tab, uint64_t key)
{
    uint32_t h = mix(key);
    for (int i = 0; i < GPROBE; i++) {
        gslot_t *s = &tab[(h + i) & (GSLOTS - 1)];
        if (!s->key || s->key == key) return s;
    }
    return NULL;
}

/// Drop the older half: rebuild the table with the newer half's glyphs only, and start filling the older half.
static void flip(void)
{
    memset(gtab2, 0, GSLOTS * sizeof(gslot_t));
    int n = 0;
    for (int i = 0; i < GSLOTS; i++) {
        gslot_t *s = &gtab[i];
        if (!s->key || s->half != newer) continue;
        gslot_t *d = slot_for(gtab2, s->key);
        if (d) { *d = *s; n++; }
    }
    gslot_t *t = gtab; gtab = gtab2; gtab2 = t;
    gcount = n;
    newer ^= 1;
    arena_used = 0;
    st_counts.glyph_flips++;
}

static uint8_t *arena_alloc(size_t n, bool may_flip)
{
    n = (n + 3) & ~(size_t)3;
    if (n > ARENA_HALF) return NULL;
    if (arena_used + n > ARENA_HALF) {
        if (!may_flip) return NULL;
        flip();
    }
    uint8_t *p = arena[newer] + arena_used;
    arena_used += n;
    return p;
}

/// A glyph's bitmap at this size and quarter-pixel position (w or h 0: nothing to draw). Good until the next call.
static const gslot_t *glyph(int fid, int gi, int q, int phase)
{
    static gslot_t none;
    font_t *f = font_of(fid);
    if (!f || !gtab || !arena[0] || !arena[1]) return &none;
    uint64_t key = 1ULL << 63 | (uint64_t)fid << 32 | (uint64_t)q << 20 | (uint64_t)phase << 16 | (uint32_t)gi;
    gslot_t *s = slot_for(gtab, key);
    if (s && s->key == key) {
        st_counts.glyph_hits++;
        if (s->half != newer && s->w > 0) {   // in use again: into the newer half, if there's room without a flip
            uint8_t *p = arena_alloc((size_t)s->w * s->h, false);
            if (p) { memcpy(p, s->bm, (size_t)s->w * s->h); s->bm = p; s->half = newer; }
        }
        return s;
    }
    st_counts.glyph_misses++;
    float sc = em_scale(f, q), sx = phase / 4.0f;
    int x0, y0, x1, y1;
    stbtt_GetGlyphBitmapBoxSubpixel(&f->info, gi, sc, sc, sx, 0, &x0, &y0, &x1, &y1);
    int w = x1 - x0, h = y1 - y0;
    if (w < 0 || h < 0 || w > 1024 || h > 1024) w = h = 0;
    if (gcount >= GSLOTS * 3 / 4) flip();           // the table's getting full: drop the older half's glyphs
    uint8_t *bm = NULL;
    if (w > 0 && h > 0) {
        bm = arena_alloc((size_t)w * h, true);        // (may flip: the table is rebuilt, so look the slot up after)
        if (!bm) w = h = 0;
    }
    s = slot_for(gtab, key);
    if (!s) {
        flip();                                       // a long probe run: rebuild (bm, if any, stays until the next)
        s = slot_for(gtab, key);
        if (!s) return &none;
    }
    if (bm) {
        scratch_used = 0;
        int64_t tr0 = esp_timer_get_time();
#ifdef HOST
        { extern void host_sem_time(bool); host_sem_time(true); }   // (tools/host prices a glyph at the board's cost instead)
#endif
        stbtt_MakeGlyphBitmapSubpixel(&f->info, bm, w, h, w, sc, sc, sx, 0, gi);
        text_raster_us += esp_timer_get_time() - tr0; text_raster_n++;
        for (int i = 0; i < w * h; i++) bm[i] = gamma_lut[bm[i]];
#ifdef HOST
        { extern void host_sem_time(bool); host_sem_time(false); }
#endif
    }
    if (!s->key) gcount++;
    int half = bm ? (bm >= arena[1] && bm < arena[1] + ARENA_HALF) : newer;   // the half its bitmap is in
    *s = (gslot_t){ key, bm, (int16_t)w, (int16_t)h, (int16_t)x0, (int16_t)y0, (uint8_t)half };
    return s;
}
#endif

// ----- runs: a line's glyphs, one after another -----

typedef struct {
    int fid, gi;
    float x;          // where the glyph's origin sits (tracking's first half included), px from the run's start
} placed_t;

typedef void (*place_fn)(void *ctx, const placed_t *g, int q);

/// Lays out s[0…n) (n < 0: to the NUL) and calls place for each glyph (if place isn't NULL). Returns the width.
static float run(const fig_text_style_t *st, const char *s, int n, place_fn place, void *ctx)
{
    init();
    font_t *f = font_of(st->font), *fb = font_of(TF_MONO);
    if (!f || !s) return 0;
    int q = size_q(st->size);
    float sc = em_scale(f, q), scb = fb ? em_scale(fb, q) : 0, pen = 0, tr = st->tracking;
    const char *e = end_of(s, n);
    int prev = -1;
    while (s < e) {
        uint32_t cp;
        s = utf8_next(s, e, &cp);
        if (cp < 0x20 || (cp >= 0x7F && cp < 0xA0)) continue;   // control characters take no room
        int fid = st->font, gi = glyph_index(f, cp);
        font_t *gf = f;
        float gsc = sc;
        if (!gi && fb && f != fb) {
            int g2 = glyph_index(fb, cp);
            if (g2) { fid = TF_MONO; gi = g2; gf = fb; gsc = scb; }
        }
        if (prev >= 0 && gf == f && fid == st->font) pen += kern(f, prev, gi) * sc;
        int adv, lsb;
        stbtt_GetGlyphHMetrics(&gf->info, gi, &adv, &lsb);
        if (place) {
            placed_t g = { fid, gi, pen + tr / 2 };
            place(ctx, &g, q);
        }
        pen += adv * gsc + tr;
        prev = fid == st->font ? gi : -1;
    }
    return pen;
}

float fig_text_width_n(const fig_text_style_t *st, const char *s, int n) { return run(st, s, n, NULL, NULL); }
float fig_text_width(const fig_text_style_t *st, const char *s) { return run(st, s, -1, NULL, NULL); }

static inline uint32_t rgb8(fig_color_t c)
{
    int r = (int)lroundf(fminf(fmaxf(c.r, 0), 1) * 255), g = (int)lroundf(fminf(fmaxf(c.g, 0), 1) * 255);
    int b = (int)lroundf(fminf(fmaxf(c.b, 0), 1) * 255);
    return (uint32_t)(r << 16 | g << 8 | b);
}
static inline int alpha256(float a) { return a <= 0 ? 0 : a >= 1 ? 256 : (int)(a * 256 + 0.5f); }

/// Splits a pen position into a whole pixel and a quarter-pixel phase.
static inline void snap(float x, int *ix, int *phase)
{
#if GFX_BANDS
    int q = (int)floorf(x * (4 / GLYPH_PHASE) + 0.5f) * GLYPH_PHASE;
#else
    int q = (int)floorf(x * 4 + 0.5f);
#endif
    *ix = q >> 2;            // (arithmetic shift: floor for negatives too)
    *phase = q & 3;
}

// drawing straight into the frame
typedef struct { float x; int y; uint32_t c; int a; } draw_ctx;

#if GFX_BANDS
#ifdef HOST
static void keep(void *ctx, const placed_t *p, int q) { (void)ctx; for (int ph = 0; ph < 4; ph += GLYPH_PHASE) glyph_ref(p->fid, p->gi, q, ph); }
/// Every letter of s in st at every place it may be drawn at, into the store (tools/board/make-glyphs.py).
void text__keep(const fig_text_style_t *st, const char *s) { fig_text_style_t ps = fig_text_scaled(st, FIG_REF_K); run(&ps, s, -1, keep, NULL); }
#endif
static gpos_t held[48];                // the glyphs of the run being drawn (recorded together)
static int nheld;
static void flush(const draw_ctx *d) { if (nheld) glyphs_draw(held, nheld, 0, 0, d->c, d->a, NULL); nheld = 0; }
static void place_frame(void *vctx, const placed_t *p, int q)
{
    draw_ctx *d = vctx;
    int ix, ph;
    snap(d->x + p->x, &ix, &ph);
    gref_t r = glyph_ref(p->fid, p->gi, q, ph);
    if (!r) return;
    if (nheld == 48) flush(d);
    held[nheld++] = (gpos_t){ r, (int16_t)ix, (int16_t)d->y };
}
#else
static void place_frame(void *vctx, const placed_t *p, int q)
{
    draw_ctx *d = vctx;
    int ix, ph;
    snap(d->x + p->x, &ix, &ph);
    const gslot_t *g = glyph(p->fid, p->gi, q, ph);
    if (g->w <= 0 || g->h <= 0) return;
    int gx = ix + g->ox, gy = d->y + g->oy;
    gfx_touch(gx, gy, gx + g->w, gy + g->h);
    for (int j = 0; j < g->h; j++) gfx_cov_row(gx, gy + j, g->bm + j * g->w, g->w, d->c, d->a);
}
static inline void flush(const draw_ctx *d) { }
#endif

float fig_text_draw_n(const fig_text_style_t *st, float x, float y, const char *s, int n, fig_color_t c, float a)
{
    draw_ctx d = { x, (int)floorf(y + 0.5f), rgb8(c), alpha256(a) };
    if (d.a == 0) return run(st, s, n, NULL, NULL);
    {   // the frame's hash (gfx.h): the style, the string, where, the colour
        const float v[10] = { st->font, st->size, st->line, st->tracking, x, (float)d.y, c.r, c.g, c.b, a };
        gfx_hash_f(70, v, 10);
        gfx_hash_bytes(s, n < 0 ? strlen(s) : strnlen(s, (size_t)n));
        if (gfx_probing()) return run(st, s, n, NULL, NULL);
    }
#if GFX_SCALED
    {   // reference px → the panel: the style and the pen at its scale, rasterised there (the width given back in reference px)
        fig_text_style_t ps = fig_text_scaled(st, FIG_REF_K);
        d.x = gfx_px(x); d.y = (int)floorf(gfx_px(y) + 0.5f);
        float w = run(&ps, s, n, place_frame, &d) / FIG_REF_K;
        flush(&d);
        return w;
    }
#endif
    float w = run(st, s, n, place_frame, &d);
    flush(&d);
    return w;
}

float fig_text_draw(const fig_text_style_t *st, float x, float y, const char *s, fig_color_t c, float a)
{
    return fig_text_draw_n(st, x, y, s, -1, c, a);
}

// ----- metrics and styles -----

float fig_text_ascent(const fig_text_style_t *st)
{
    init();
    font_t *f = font_of(st->font);
    return f ? f->ascent * em_scale(f, size_q(st->size)) : 0;
}

float fig_text_descent(const fig_text_style_t *st)
{
    init();
    font_t *f = font_of(st->font);
    return f ? f->descent * em_scale(f, size_q(st->size)) : 0;
}

float fig_text_cap_height(const fig_text_style_t *st)
{
    init();
    font_t *f = font_of(st->font);
    return f ? f->cap * em_scale(f, size_q(st->size)) : 0;
}

float fig_text_baseline(const fig_text_style_t *st)
{
    // Compose's LineHeightStyle.Alignment.Proportional: the room the line height adds (or takes) is shared by ascent
    // and descent in proportion
    float a = fig_text_ascent(st), d = fig_text_descent(st);
    return a + d > 0 ? st->line * a / (a + d) : 0;
}

fig_text_style_t fig_text_scaled(const fig_text_style_t *st, float k)
{
    return (fig_text_style_t){ st->font, st->size * k, st->line * k, st->tracking * k };
}

fig_text_style_t fig_text_mono(const fig_text_style_t *st) { return (fig_text_style_t){ TF_MONO, st->size, st->line, 0 }; }

// ----- wrapping -----

static const char ELLIPSIS[] = "\xE2\x80\xA6";   // …

static inline bool is_space(char c) { return c == ' '; }

/// The longest prefix of s[0…n) (whole codepoints) no wider than w. At least one codepoint when must is set.
static int fit_chars(const fig_text_style_t *st, const char *s, int n, float w, bool must)
{
    const char *p = s, *e = s + n, *ok = s;
    while (p < e) {
        uint32_t cp;
        const char *q = utf8_next(p, e, &cp);
        if (run(st, s, (int)(q - s), NULL, NULL) > w) break;
        ok = p = q;
    }
    if (ok == s && must && n > 0) { uint32_t cp; ok = utf8_next(s, e, &cp); }
    return (int)(ok - s);
}

int fig_text_wrap(const fig_text_style_t *st, const char *s, float top, const fig_text_box_t *box, fig_text_line_t *lines, int cap)
{
    if (!s || cap <= 0) return 0;
    int max = box->max_lines > 0 && box->max_lines < cap ? box->max_lines : cap;
    // each line's span first: where the box stops having room, the text stops (and the line before ends in …)
    float x0s[16], x1s[16];
    if (max > 16) max = 16;
    for (int i = 0; i < max; i++) {
        float lt = top + i * st->line;
        x0s[i] = box->x0; x1s[i] = box->x1;
        if (box->span && !box->span(box->ctx, i, lt, lt + st->line, &x0s[i], &x1s[i])) { max = i; break; }
        if (x1s[i] < x0s[i]) x1s[i] = x0s[i];
    }
    const char *p = s, *end = s + strlen(s);
    float ew = fig_text_width(st, ELLIPSIS);
    int n = 0;
    while (n < max && p < end) {
        while (p < end && is_space(*p)) p++;
        if (p >= end) break;
        float w = x1s[n] - x0s[n];
        bool last = n == max - 1;
        // the longest run of whole words that fits
        const char *brk = NULL, *q = p;
        for (;;) {
            const char *e = q;
            while (e < end && !is_space(*e) && *e != '\n') e++;
            if (run(st, p, (int)(e - p), NULL, NULL) > w) {
                if (!brk) brk = p + fit_chars(st, p, (int)(e - p), w, true);   // one word longer than the line
                break;
            }
            brk = e;
            if (e >= end || *e == '\n') break;
            q = e + 1;
            while (q < end && is_space(*q)) q++;
            if (q >= end || *q == '\n') { brk = q; break; }
        }
        const char *le = brk;
        while (le > p && is_space(le[-1])) le--;
        const char *rest = brk;
        while (rest < end && is_space(*rest)) rest++;
        if (rest < end && *rest == '\n') rest++;
        fig_text_line_t *L = &lines[n];
        L->s = p; L->n = (int)(le - p); L->x0 = x0s[n]; L->x1 = x1s[n]; L->ellipsis = false;
        if (last && rest < end) {
            // more to say than room: the line that fits with … after it
            L->n = fit_chars(st, p, L->n, w - ew, false);
            while (L->n > 0 && is_space(p[L->n - 1])) L->n--;
            L->ellipsis = true;
        }
        L->width = run(st, L->s, L->n, NULL, NULL) + (L->ellipsis ? ew : 0);
        n++;
        p = rest;
    }
    return n;
}

static float align_x(const fig_text_line_t *L, fig_text_align_t al)
{
    return al == FIG_TEXT_LEFT ? L->x0 : al == FIG_TEXT_RIGHT ? L->x1 - L->width : (L->x0 + L->x1 - L->width) / 2;
}

int fig_text_draw_box(const fig_text_style_t *st, const char *s, float top, const fig_text_box_t *box, fig_text_align_t align, fig_color_t c,
                  float a)
{
    fig_text_line_t lines[8];
    int n = fig_text_wrap(st, s, top, box, lines, 8);
    float base = fig_text_baseline(st);
    for (int i = 0; i < n; i++) {
        float x = align_x(&lines[i], align), y = top + i * st->line + base;
        float w = fig_text_draw_n(st, x, y, lines[i].s, lines[i].n, c, a);
        if (lines[i].ellipsis) fig_text_draw(st, x + w, y, ELLIPSIS, c, a);
    }
    return n;
}

bool fig_text_span_circle(void *ctx, int line, float top, float bottom, float *x0, float *x1)
{
    (void)line;
    const fig_text_circle_t *c = ctx;
    float r = c->r - c->margin;
    // the narrowest chord over the box's height: at whichever edge is further from the centre (if the box straddles
    // the centre, the wider middle doesn't count)
    float dy = fmaxf(fabsf(top - c->cy), fabsf(bottom - c->cy));
    if (dy >= r) return false;
    float half = sqrtf(r * r - dy * dy);
    *x0 = c->cx - half; *x1 = c->cx + half;
    return true;
}

#if GFX_BANDS
// ----- layers: a laid-out string and where each of its glyphs goes on the panel (their bitmaps are in the store) -----

typedef struct {
    fig_text_layer_t pub;             // (.cov NULL: nothing outside this file reads it)
    uint32_t hash, tick;
    float size, line, tracking, wrap_w;
    char *str;                        // the string, then the glyphs, in one block (NULL: free)
    gpos_t *g;                        // panel px from the layer's top left
    int16_t box[4];                   // what they cover
    int16_t ng, max_lines;
    uint16_t bytes;
    uint8_t font, align;
} layer_t;

#define LAYERS 80
#undef TEXT_LAYER_BUDGET
#define TEXT_LAYER_BUDGET (14 * 1024 * (sizeof(void *) / 4))
static layer_t *layers;
static size_t layer_bytes;
static uint32_t layer_tick;
static int layer_misses;

static bool layers_init(void)
{
    layers = heap_caps_calloc(LAYERS, sizeof(layer_t), MALLOC_CAP_8BIT);
    return layers != NULL;
}
static void layer_free(layer_t *l)
{
    if (!l->str) return;
    heap_caps_free(l->str);
    layer_bytes -= l->bytes;
    memset(l, 0, sizeof *l);
}

typedef struct { float x; int y, n, cap; gpos_t *g; } layer_ctx;
static void place_layer(void *vctx, const placed_t *p, int q)
{
    layer_ctx *d = vctx;
    int ix, ph;
    snap(d->x + p->x, &ix, &ph);
    gref_t r = glyph_ref(p->fid, p->gi, q, ph);
    if (r && d->n < d->cap) d->g[d->n++] = (gpos_t){ r, (int16_t)ix, (int16_t)d->y };
}

const fig_text_layer_t *fig_text_layer(const fig_text_style_t *st, const char *s, float wrap_w, int max_lines, fig_text_align_t align)
{
    init();
    if (!layers || !s) return NULL;
    if (wrap_w <= 0) max_lines = 1;
    if (max_lines <= 0 || max_lines > 16) max_lines = 16;
    size_t slen = strlen(s);
    struct { uint8_t font, align; int16_t max_lines; float size, line, tracking, wrap_w; } k = {
        st->font, (uint8_t)align, (int16_t)max_lines, st->size, st->line, st->tracking, wrap_w };
    uint32_t h = dl_hash(dl_hash(2166136261u, &k, sizeof k), s, slen);
    layer_t *slot = NULL;
    for (int i = 0; i < LAYERS; i++) {
        layer_t *l = &layers[i];
        if (!l->str) { if (!slot) slot = l; continue; }
        if (l->hash == h && l->font == k.font && l->align == k.align && l->max_lines == k.max_lines && l->size == k.size &&
            l->line == k.line && l->tracking == k.tracking && l->wrap_w == k.wrap_w && strcmp(l->str, s) == 0) {
            l->tick = ++layer_tick;
            return &l->pub;
        }
    }
    layer_misses++;

    fig_text_line_t *lines = heap_caps_malloc(16 * sizeof *lines, MALLOC_CAP_8BIT);
    if (!lines) return NULL;
    int n, chars = 0;
    float box_w;
    if (wrap_w > 0) {
        fig_text_box_t box = { 0, wrap_w, NULL, NULL, max_lines };
        n = fig_text_wrap(st, s, 0, &box, lines, 16);
        box_w = wrap_w;
    } else {
        lines[0] = (fig_text_line_t){ s, (int)slen, run(st, s, (int)slen, NULL, NULL), 0, 0, false };
        lines[0].x1 = lines[0].width;
        n = 1;
        box_w = lines[0].width;
    }
    for (int i = 0; i < n; i++) chars += lines[i].n + lines[i].ellipsis;        // (bytes: no fewer than its glyphs)
    size_t at = (slen + 1 + 7) & ~(size_t)7, bytes = at + (size_t)chars * sizeof(gpos_t);
    if (bytes > TEXT_LAYER_BUDGET) { heap_caps_free(lines); return NULL; }
    while (layer_bytes + bytes > TEXT_LAYER_BUDGET || !slot) {                  // room: the least recently used go
        layer_t *old = NULL;
        for (int i = 0; i < LAYERS; i++) if (layers[i].str && (!old || layers[i].tick < old->tick)) old = &layers[i];
        if (!old) break;
        layer_free(old);
        if (!slot) slot = old;
    }
    char *blk = slot ? heap_caps_malloc(bytes, MALLOC_CAP_8BIT) : NULL;
    if (!blk) { heap_caps_free(lines); return NULL; }
    memcpy(blk, s, slen + 1);
    fig_text_style_t rs = fig_text_scaled(st, FIG_REF_K);                        // laid out in st's px, placed in the panel's
    layer_ctx d = { 0, 0, 0, chars, (gpos_t *)(void *)(blk + at) };
    float base = fig_text_baseline(st);
    for (int i = 0; i < n; i++) {
        d.x = align_x(&lines[i], align) * FIG_REF_K; d.y = (int)floorf((i * st->line + base) * FIG_REF_K + 0.5f);
        float w = run(&rs, lines[i].s, lines[i].n, place_layer, &d);
        if (lines[i].ellipsis) { d.x += w; run(&rs, ELLIPSIS, -1, place_layer, &d); }
    }
    int b[4] = { 1 << 14, 1 << 14, -(1 << 14), -(1 << 14) };
    for (int i = 0; i < d.n; i++) {
        const ghdr_t *g = glyphs_at(d.g[i].g);
        int x = d.g[i].x + g->ox, y = d.g[i].y + g->oy;
        if (x < b[0]) b[0] = x;
        if (y < b[1]) b[1] = y;
        if (x + g->w > b[2]) b[2] = x + g->w;
        if (y + g->h > b[3]) b[3] = y + g->h;
    }
    if (!d.n) b[0] = b[1] = b[2] = b[3] = 0;
    *slot = (layer_t){ { 0, 0, 0, 0, box_w, n * st->line, (int16_t)n, n > 0 && lines[n - 1].ellipsis, NULL }, h, ++layer_tick,
                       k.size, k.line, k.tracking, k.wrap_w, blk, d.g, { (int16_t)b[0], (int16_t)b[1], (int16_t)b[2], (int16_t)b[3] },
                       (int16_t)d.n, k.max_lines, (uint16_t)bytes, k.font, k.align };
    slot->pub.ox = (int16_t)floorf(b[0] / FIG_REF_K); slot->pub.oy = (int16_t)floorf(b[1] / FIG_REF_K);
    slot->pub.w = (int16_t)(ceilf(b[2] / FIG_REF_K) - slot->pub.ox); slot->pub.h = (int16_t)(ceilf(b[3] / FIG_REF_K) - slot->pub.oy);
    layer_bytes += bytes;
    heap_caps_free(lines);
    return &slot->pub;
}

#ifdef HOST
/// A layer's coverage in reference px (w × h of its public part), for the harness's checks of what text covers.
const uint8_t *text__layer_cov(const fig_text_layer_t *l)
{
    extern void glyphs_pixels(gref_t r, uint8_t *o);
    static uint8_t *cov; static size_t cap;
    const layer_t *L = (const layer_t *)(const void *)l;
    size_t n = (size_t)(l->w > 0 ? l->w : 0) * (l->h > 0 ? l->h : 0);
    if (n > cap) { free(cov); cov = malloc(n); cap = cov ? n : 0; }
    if (!cov || !n) return NULL;
    memset(cov, 0, n);
    for (int i = 0; i < L->ng; i++) {
        const ghdr_t *g = glyphs_at(L->g[i].g);
        uint8_t *px = malloc((size_t)g->w * g->h);
        if (!px) continue;
        glyphs_pixels(L->g[i].g, px);
        for (int y = 0; y < g->h; y++) for (int x = 0; x < g->w; x++) {
            int X = (int)floorf((L->g[i].x + g->ox + x + 0.5f) / FIG_REF_K) - l->ox, Y = (int)floorf((L->g[i].y + g->oy + y + 0.5f) / FIG_REF_K) - l->oy;
            if (X < 0 || Y < 0 || X >= l->w || Y >= l->h) continue;
            uint8_t *o = &cov[Y * l->w + X], v = px[y * g->w + x];
            if (v > *o) *o = v;
        }
        free(px);
    }
    return cov;
}
#endif

void fig_text_layer_draw(const fig_text_layer_t *l, float x, float y, fig_color_t c, float a)
{
    if (!l || l->w <= 0 || l->h <= 0) return;
    const layer_t *L = (const layer_t *)(const void *)l;
    glyphs_draw(L->g, L->ng, (int)floorf(gfx_px(x) + 0.5f), (int)floorf(gfx_px(y) + 0.5f), rgb8(c), alpha256(a), L->box);
}

void fig_text_layer_draw_scaled(const fig_text_layer_t *l, float x, float y, float k, fig_color_t c, float a)
{
    if (!l || l->w <= 0 || l->h <= 0 || !(k > 0.01f)) return;
    if (fabsf(k - 1) < 1e-4f) { fig_text_layer_draw(l, x, y, c, a); return; }
    const layer_t *L = (const layer_t *)(const void *)l;
    glyphs_draw_scaled(L->g, L->ng, gfx_px(x), gfx_px(y), k, rgb8(c), alpha256(a), L->box);
}

// ----- curved text's glyphs (ui/curved_text.c) -----

/// The size a font is kept at for drawing it at px (panel px): its type role's nearest; px itself when it has none.
float text__rest_px(int font, float px)
{
    static const fig_text_style_t *const ROLES[] = { &FIG_TYPE_ARC_LARGE, &FIG_TYPE_ARC_MEDIUM, &FIG_TYPE_ARC_SMALL, &FIG_TYPE_TITLE_LARGE,
        &FIG_TYPE_TITLE_MEDIUM, &FIG_TYPE_TITLE_SMALL, &FIG_TYPE_LABEL_LARGE, &FIG_TYPE_LABEL_MEDIUM, &FIG_TYPE_LABEL_SMALL, &FIG_TYPE_BODY_LARGE,
        &FIG_TYPE_BODY_MEDIUM, &FIG_TYPE_BODY_SMALL, &FIG_TYPE_BODY_EXTRA_SMALL, &FIG_TYPE_BODY_SMALL_PROMINENT, &FIG_TYPE_BODY_MEDIUM_PROMINENT };
    float best = px, bd = 1e9f;
    for (size_t i = 0; i < sizeof ROLES / sizeof *ROLES; i++) {
        if (ROLES[i]->font != font) continue;
        float p = ROLES[i]->size * FIG_REF_K, d = fabsf(p - px);
        if (d < bd) { bd = d; best = p; }
    }
    return best;
}
/// The font as stb_truetype knows it (curved text lays its own glyphs out).
const void *text__font(int font) { init(); font_t *f = font_of(font); return f ? &f->info : NULL; }
uint32_t text__glyph(int font, uint32_t cp, float px, int phase)
{
    init();
    font_t *f = font_of(font);
    if (!f) return 0;
    int gi = glyph_index(f, cp);
    return glyph_ref(font, gi, size_q(px), phase);
}

// ----- housekeeping -----

void text_flush(void) { for (int i = 0; layers && i < LAYERS; i++) layer_free(&layers[i]); }
/// Before a frame is recorded: a store that filled up starts again, and the layers' glyphs with it.
void text__frame(void)
{
    if (!glyphs_frame()) return;
    text_flush();
    gfx_invalidate();
}
void text_stats(text_stats_t *out)
{
    memset(out, 0, sizeof *out);
    int bytes;
    glyphs_stats(&out->glyphs, &bytes, &out->glyph_misses);
    out->glyph_arena_used = (size_t)bytes;
    for (int i = 0; layers && i < LAYERS; i++) out->layers += layers[i].str != NULL;
    out->layer_misses = layer_misses;
    out->layer_bytes = layer_bytes;
}
#else
// ----- layers -----

typedef struct {
    bool used;
    uint32_t hash, tick;
    size_t bytes;
    uint8_t font;
    float size, line, tracking, wrap_w;
    float rk;                         // rasterised at this scale of its style (1; the panel's copy of a layer: FIG_REF_K)
    int16_t max_lines;
    uint8_t align;
    char *str;                        // the string, then the coverage, in one block
    fig_text_layer_t pub;
} layer_t;

#define LAYERS 128
static layer_t *layers;
static size_t layer_bytes;
static uint32_t layer_tick;
#if GFX_SCALED
// on a panel that isn't 466 px: each layer drawn has a copy rasterised at the panel's scale (laid out as the layer, so the
// lines break where they do in the reference space), kept in a pool of their own, so making one never drops a layer a
// caller holds (fig_text.h: a pointer is good until the next fig_text_layer call)
static layer_t *players;
static size_t player_bytes;
static uint32_t player_tick;
#endif
static uint8_t *row_buf;              // one scaled row
static int16_t *col_x0;               // a scaled draw's source column for each destination column, and its fraction
static uint8_t *col_fx;

static bool layers_init(void)
{
    layers = heap_caps_calloc(LAYERS, sizeof(layer_t), PSRAM);
#if GFX_SCALED
    players = heap_caps_calloc(LAYERS, sizeof(layer_t), PSRAM);
    if (!players) return false;
#endif
    row_buf = heap_caps_malloc(FIG_W, PSRAM);
    col_x0 = heap_caps_malloc(FIG_W * sizeof(int16_t), PSRAM);
    col_fx = heap_caps_malloc(FIG_W, PSRAM);
    return layers && row_buf && col_x0 && col_fx;
}

static uint32_t fnv(uint32_t h, const void *p, size_t n)
{
    const uint8_t *b = p;
    for (size_t i = 0; i < n; i++) h = (h ^ b[i]) * 16777619u;
    return h;
}

static void layer_free_in(layer_t *l, size_t *bytes)
{
    if (!l->used) return;
    heap_caps_free(l->str);
    *bytes -= l->bytes;
    memset(l, 0, sizeof *l);
}
static void layer_free(layer_t *l) { layer_free_in(l, &layer_bytes); }

// rendering a layer: first the ink's bounds, then the glyphs into the bitmap
typedef struct { float x; int y; int x0, y0, x1, y1; uint8_t *bm; int w, h, bx, by; } layer_ctx;

static void place_bounds(void *vctx, const placed_t *p, int q)
{
    layer_ctx *d = vctx;
    font_t *f = font_of(p->fid);
    int ix, ph, a, b, c, e;
    snap(d->x + p->x, &ix, &ph);
    stbtt_GetGlyphBitmapBoxSubpixel(&f->info, p->gi, em_scale(f, q), em_scale(f, q), ph / 4.0f, 0, &a, &b, &c, &e);
    if (c <= a || e <= b) return;
    if (ix + a < d->x0) d->x0 = ix + a;
    if (d->y + b < d->y0) d->y0 = d->y + b;
    if (ix + c > d->x1) d->x1 = ix + c;
    if (d->y + e > d->y1) d->y1 = d->y + e;
}

static void place_layer(void *vctx, const placed_t *p, int q)
{
    layer_ctx *d = vctx;
    int ix, ph;
    snap(d->x + p->x, &ix, &ph);
    const gslot_t *g = glyph(p->fid, p->gi, q, ph);
    for (int j = 0; j < g->h; j++) {
        int y = d->y + g->oy + j - d->by;
        if (y < 0 || y >= d->h) continue;
        for (int i = 0; i < g->w; i++) {
            int x = ix + g->ox + i - d->bx;
            if (x < 0 || x >= d->w) continue;
            int v = g->bm[j * g->w + i];
            if (!v) continue;
            uint8_t *o = &d->bm[y * d->w + x];
            *o = (uint8_t)(*o + v - (*o * v + 127) / 255);   // two glyphs over one pixel: 1 − (1 − a)(1 − b)
        }
    }
}

/// A layer from its pool (the layers, or on a scaled panel the panel's copies): laid out with st, rasterised at st × rk.
static const fig_text_layer_t *layer_make(layer_t *pool, size_t *pool_bytes, uint32_t *tick, const fig_text_style_t *st,
                                          const char *s, float wrap_w, int max_lines, fig_text_align_t align, float rk)
{
    init();
    if (!pool || !s) return NULL;
    if (wrap_w <= 0) max_lines = 1;
    if (max_lines <= 0 || max_lines > 16) max_lines = 16;
    size_t slen = strlen(s);
    struct { uint8_t font, align; int16_t max_lines; float size, line, tracking, wrap_w; } k = {
        st->font, (uint8_t)align, (int16_t)max_lines, st->size, st->line, st->tracking, wrap_w };
    uint32_t h = fnv(fnv(2166136261u, &k, sizeof k), s, slen);
    if (rk != 1) h = fnv(h, &rk, sizeof rk);
    layer_t *free_slot = NULL;
    for (int i = 0; i < LAYERS; i++) {
        layer_t *l = &pool[i];
        if (!l->used) { if (!free_slot) free_slot = l; continue; }
        if (l->hash == h && l->font == k.font && l->align == k.align && l->max_lines == k.max_lines &&
            l->size == k.size && l->line == k.line && l->tracking == k.tracking && l->wrap_w == k.wrap_w &&
            l->rk == rk && strcmp(l->str, s) == 0) {
            l->tick = ++*tick;
            st_counts.layer_hits++;
            return &l->pub;
        }
    }
    st_counts.layer_misses++;

    // lay it out (in st's px), then rasterise at rk (rs: the style there; 1: st itself)
    fig_text_style_t rsv = fig_text_scaled(st, rk);
    const fig_text_style_t *rs = rk == 1 ? st : &rsv;
    fig_text_line_t lines[16];
    int n;
    float box_w;
    if (wrap_w > 0) {
        fig_text_box_t box = { 0, wrap_w, NULL, NULL, max_lines };
        n = fig_text_wrap(st, s, 0, &box, lines, 16);
        box_w = wrap_w;
    } else {
        lines[0] = (fig_text_line_t){ s, (int)slen, run(st, s, (int)slen, NULL, NULL), 0, 0, false };
        lines[0].x1 = lines[0].width;
        n = 1;
        box_w = lines[0].width;
    }
    float base = fig_text_baseline(st);
    layer_ctx d = { 0, 0, 1 << 30, 1 << 30, -(1 << 30), -(1 << 30), NULL, 0, 0, 0, 0 };
    for (int i = 0; i < n; i++) {
        d.x = align_x(&lines[i], align) * rk; d.y = (int)floorf((i * st->line + base) * rk + 0.5f);
        float w = run(rs, lines[i].s, lines[i].n, place_bounds, &d);
        if (lines[i].ellipsis) { float x = d.x; d.x += w; run(rs, ELLIPSIS, -1, place_bounds, &d); d.x = x; }
    }
    int w = d.x1 > d.x0 ? d.x1 - d.x0 : 0, hgt = d.y1 > d.y0 ? d.y1 - d.y0 : 0;
    size_t bytes = slen + 1 + (size_t)w * hgt;
    if (bytes > TEXT_LAYER_BUDGET) return NULL;

    // room: the least recently used go
    while (*pool_bytes + bytes > TEXT_LAYER_BUDGET || !free_slot) {
        layer_t *old = NULL;
        for (int i = 0; i < LAYERS; i++)
            if (pool[i].used && (!old || pool[i].tick < old->tick)) old = &pool[i];
        if (!old) break;
        layer_free_in(old, pool_bytes);
        if (!free_slot) free_slot = old;
    }
    if (!free_slot) return NULL;
    char *blk = heap_caps_malloc(bytes, PSRAM);
    if (!blk) return NULL;
    memcpy(blk, s, slen + 1);
    uint8_t *bm = (uint8_t *)blk + slen + 1;
    memset(bm, 0, (size_t)w * hgt);
    d.bm = bm; d.w = w; d.h = hgt; d.bx = d.x0; d.by = d.y0;
    for (int i = 0; i < n && w > 0 && hgt > 0; i++) {
        d.x = align_x(&lines[i], align) * rk; d.y = (int)floorf((i * st->line + base) * rk + 0.5f);
        float lw = run(rs, lines[i].s, lines[i].n, place_layer, &d);
        if (lines[i].ellipsis) { d.x += lw; run(rs, ELLIPSIS, -1, place_layer, &d); }
    }
    layer_t *l = free_slot;
    *l = (layer_t){ true, h, ++*tick, bytes, k.font, k.size, k.line, k.tracking, k.wrap_w, rk, k.max_lines, k.align,
                    blk, { (int16_t)w, (int16_t)hgt, (int16_t)(w ? d.x0 : 0), (int16_t)(hgt ? d.y0 : 0), box_w * rk,
                           n * st->line * rk, (int16_t)n, n > 0 && lines[n - 1].ellipsis, bm } };
    *pool_bytes += bytes;
    return &l->pub;
}

const fig_text_layer_t *fig_text_layer(const fig_text_style_t *st, const char *s, float wrap_w, int max_lines, fig_text_align_t align)
{
    init();
    return layer_make(layers, &layer_bytes, &layer_tick, st, s, wrap_w, max_lines, align, 1);
}

/// The frame's hash (gfx.h): a layer by what it holds (a cached text layer by its key; any other, an icon, by its bytes),
/// where and how it's drawn. True in a probe (draw nothing).
static bool probe_layer(int tag, const fig_text_layer_t *l, float x, float y, float k, fig_color_t c, float a)
{
    const char *p = (const char *)l, *lo = (const char *)layers, *hi = lo + sizeof(layer_t) * LAYERS;
    uint32_t id;
    if (layers && p >= lo && p < hi) {
        const layer_t *L = (const layer_t *)(p - offsetof(layer_t, pub));
        id = L->hash;
        if (L->str) gfx_hash_bytes(L->str, strlen(L->str));
    }
    else { gfx_hash_bytes(l->cov, (size_t)l->w * l->h); id = 0; }
    gfx_hash_bytes(&id, sizeof id);
    const float v[8] = { l->w, l->h, l->ox, l->oy, x, y, k, a };
    gfx_hash_f(60 + tag, v, 8);
    const float cv[3] = { c.r, c.g, c.b };
    gfx_hash_f(63, cv, 3);
    return gfx_probing();
}

/// A layer scaled by k about (x, y), in panel px: bilinear, 16.16 fixed point, any fraction of a pixel (no hashing).
static void layer_scaled_px(const fig_text_layer_t *l, float x, float y, float k, fig_color_t c, int al)
{
    if (!l || l->w <= 0 || l->h <= 0 || !(k > 0.01f) || !row_buf) return;
    // the bitmap's rectangle on the frame
    float fx0 = x + l->ox * k, fy0 = y + l->oy * k, fx1 = fx0 + l->w * k, fy1 = fy0 + l->h * k;
    int dx0 = (int)floorf(fx0), dy0 = (int)floorf(fy0), dx1 = (int)ceilf(fx1), dy1 = (int)ceilf(fy1);
    if (dx0 < 0) dx0 = 0;
    if (dy0 < 0) dy0 = 0;
    if (dx1 > FIG_W) dx1 = FIG_W;
    if (dy1 > FIG_H) dy1 = FIG_H;
    int cy0, cy1;                                    // only the rows gfx_cov_row would draw (text in a scrolling window)
    gfx__cov_clip_px(&cy0, &cy1);
    if (dy0 < cy0) dy0 = cy0;
    if (dy1 > cy1) dy1 = cy1;
    if (dx0 >= dx1 || dy0 >= dy1) return;
    gfx_touch(dx0, dy0, dx1, dy1);
    uint32_t col = rgb8(c);
    // source position of a destination pixel's centre, 16.16: s = (d + ½ − origin) / k − ½
    int32_t step = (int32_t)lroundf(65536.0f / k);
    int32_t sx0 = (int32_t)lroundf(((dx0 + 0.5f - fx0) / k - 0.5f) * 65536.0f);
    int32_t sy = (int32_t)lroundf(((dy0 + 0.5f - fy0) / k - 0.5f) * 65536.0f);
    const int W = l->w, H = l->h, n = dx1 - dx0;
    // the columns once for every row (the same source column and fraction down the bitmap); [ca, cb): the ones whose
    // two source columns are both inside it, which the inner loop reads without checks
    int ca = n, cb = 0;
    for (int i = 0, sx = sx0; i < n; i++, sx += step) {
        int x0 = sx >> 16;
        col_x0[i] = (int16_t)(x0 < -2 ? -2 : x0 > W ? W : x0);
        col_fx[i] = (uint8_t)((sx >> 8) & 0xFF);
        if (x0 >= 0 && x0 + 1 < W) { if (i < ca) ca = i; cb = i + 1; }
    }
    if (ca > cb) ca = cb = 0;
    for (int dy = dy0; dy < dy1; dy++, sy += step) {
        int y0 = sy >> 16, fy = (sy >> 8) & 0xFF;   // floor, and the fraction in 1/256
        if (y0 < -1 || y0 >= H) continue;
        const uint8_t *r0 = y0 >= 0 ? l->cov + y0 * W : NULL, *r1 = y0 + 1 < H ? l->cov + (y0 + 1) * W : NULL;
        int any = 0;
        for (int i = 0; i < n; i++) {
            if (i == ca && r0 && r1) {
                // inside: both rows, both columns (most of an icon; empty corners are skipped)
                for (; i < cb; i++) {
                    int x0 = col_x0[i], fx = col_fx[i];
                    int a00 = r0[x0], a01 = r0[x0 + 1], a10 = r1[x0], a11 = r1[x0 + 1];
                    if (!(a00 | a01 | a10 | a11)) { row_buf[i] = 0; continue; }
                    int top = a00 * (256 - fx) + a01 * fx, bot = a10 * (256 - fx) + a11 * fx;
                    int v = (top * (256 - fy) + bot * fy + (1 << 15)) >> 16;
                    row_buf[i] = (uint8_t)v;
                    any |= v;
                }
                if (i >= n) break;
            }
            int x0 = col_x0[i], fx = col_fx[i];
            int a00 = 0, a01 = 0, a10 = 0, a11 = 0;
            if (x0 >= -1 && x0 < W) {
                bool in0 = x0 >= 0, in1 = x0 + 1 < W;
                if (r0) { a00 = in0 ? r0[x0] : 0; a01 = in1 ? r0[x0 + 1] : 0; }
                if (r1) { a10 = in0 ? r1[x0] : 0; a11 = in1 ? r1[x0 + 1] : 0; }
            }
            int top = a00 * (256 - fx) + a01 * fx, bot = a10 * (256 - fx) + a11 * fx;
            int v = (top * (256 - fy) + bot * fy + (1 << 15)) >> 16;
            row_buf[i] = (uint8_t)v;
            any |= v;
        }
        if (any) gfx_cov_row(dx0, dy, row_buf, n, col, al);
    }
}


#if GFX_SCALED
/// A layer of the reference space on the panel, its top-left at (x, y) panel px, scaled k: a text layer by its copy
/// rasterised at the panel's scale (crisp at rest, scaled from it while it moves); any other (an icon from
/// elsewhere) resampled.
static void layer_out_px(const fig_text_layer_t *l, float x, float y, float k, fig_color_t c, int al)
{
    const char *p = (const char *)l, *lo = (const char *)layers, *hi = lo + sizeof(layer_t) * LAYERS;
    const fig_text_layer_t *pl = NULL;
    if (layers && p >= lo && p < hi) {
        const layer_t *L = (const layer_t *)(p - offsetof(layer_t, pub));
        fig_text_style_t st = { L->font, L->size, L->line, L->tracking };
        pl = layer_make(players, &player_bytes, &player_tick, &st, L->str, L->wrap_w, L->max_lines, (fig_text_align_t)L->align, FIG_REF_K);
    }
    if (!pl) { layer_scaled_px(l, x, y, k * FIG_REF_K, c, al); return; }
    if (fabsf(k - 1) < 1e-4f) {
        if (pl->w <= 0 || pl->h <= 0) return;
        int gx = (int)floorf(x + 0.5f) + pl->ox, gy = (int)floorf(y + 0.5f) + pl->oy;
        gfx_touch(gx, gy, gx + pl->w, gy + pl->h);
        uint32_t col = rgb8(c);
        for (int j = 0; j < pl->h; j++) gfx_cov_row(gx, gy + j, pl->cov + j * pl->w, pl->w, col, al);
        return;
    }
    layer_scaled_px(pl, x, y, k, c, al);
}
#endif

void fig_text_layer_draw(const fig_text_layer_t *l, float x, float y, fig_color_t c, float a)
{
    if (!l || l->w <= 0 || l->h <= 0) return;
    if (probe_layer(0, l, x, y, 1, c, a)) return;
    int al = alpha256(a);
    if (!al) return;
#if GFX_SCALED
    layer_out_px(l, gfx_px(x), gfx_px(y), 1, c, al);
    return;
#endif
    int gx = (int)floorf(x + 0.5f) + l->ox, gy = (int)floorf(y + 0.5f) + l->oy;
    gfx_touch(gx, gy, gx + l->w, gy + l->h);
    uint32_t col = rgb8(c);
    for (int j = 0; j < l->h; j++) gfx_cov_row(gx, gy + j, l->cov + j * l->w, l->w, col, al);
}

void fig_text_layer_draw_scaled(const fig_text_layer_t *l, float x, float y, float k, fig_color_t c, float a)
{
    if (!l || l->w <= 0 || l->h <= 0 || !(k > 0.01f) || !row_buf) return;
    if (fabsf(k - 1) < 1e-4f && fabsf(x - floorf(x)) < 1e-4f && fabsf(y - floorf(y)) < 1e-4f) {
        fig_text_layer_draw(l, x, y, c, a);
        return;
    }
    if (probe_layer(1, l, x, y, k, c, a)) return;
    int al = alpha256(a);
    if (!al) return;
#if GFX_SCALED
    layer_out_px(l, gfx_px(x), gfx_px(y), k, c, al);
#else
    layer_scaled_px(l, x, y, k, c, al);
#endif
}

void text__layer_draw_px(const fig_text_layer_t *l, float x, float y, float k, fig_color_t c, float a)
{
    if (!l || l->w <= 0 || l->h <= 0 || !(k > 0.01f)) return;
    if (probe_layer(2, l, x, y, k, c, a)) return;
    int al = alpha256(a);
    if (!al) return;
    if (fabsf(k - 1) < 1e-4f && fabsf(x - floorf(x)) < 1e-4f && fabsf(y - floorf(y)) < 1e-4f) {
        int gx = (int)x + l->ox, gy = (int)y + l->oy;
        gfx_touch(gx, gy, gx + l->w, gy + l->h);
        uint32_t col = rgb8(c);
        for (int j = 0; j < l->h; j++) gfx_cov_row(gx, gy + j, l->cov + j * l->w, l->w, col, al);
        return;
    }
    layer_scaled_px(l, x, y, k, c, al);
}

// ----- housekeeping -----

void text_stats(text_stats_t *out)
{
    *out = st_counts;
    out->glyphs = gcount;
    out->glyph_arena_used = arena_used;
    int n = 0;
    for (int i = 0; layers && i < LAYERS; i++) n += layers[i].used;
    out->layers = n;
    out->layer_bytes = layer_bytes;
}

void text_flush(void)
{
    if (!ready) return;
    if (gtab) memset(gtab, 0, GSLOTS * sizeof(gslot_t));
    gcount = 0; arena_used = 0;
    for (int i = 0; layers && i < LAYERS; i++) layer_free(&layers[i]);
#if GFX_SCALED
    for (int i = 0; players && i < LAYERS; i++) layer_free_in(&players[i], &player_bytes);
#endif
}
#endif

// ----- the old gfx_text calls, on Google Sans Flex -----
//
// Their px was stbtt_ScaleForPixelHeight's: the font's ascent-to-descent height, not the em. That's kept (so ui.c's
// layout is unchanged): the em is px × upem / (ascent + descent). FONT_SANS is Google Sans Flex at wght 500, FONT_SANS_BOLD
// at 550 (wdth 110, the Wear body width), each at the instance whose optical size is nearest; no tracking.

static int compat_font(gfx_font f, float em)
{
    static const struct { uint8_t id; uint8_t sp; } sans[] = {
        { TF_GSF_W500_WD110_OP13, 13 }, { TF_GSF_W500_WD110_OP15, 15 }, { TF_GSF_W500_WD110_OP18, 18 },
        { TF_GSF_W500_WD110_OP20, 20 }, { TF_GSF_W500_WD110_OP40, 40 } };
    static const struct { uint8_t id; uint8_t sp; } bold[] = {
        { TF_GSF_W550_WD110_OP14, 14 }, { TF_GSF_W550_WD110_OP16, 16 }, { TF_GSF_W550_WD110_OP24, 24 } };
    if (f == FONT_MONO) return TF_MONO;
    float sp = em / 2;
    int best = -1;
    float bd = 1e9f;
    int n = f == FONT_SANS_BOLD ? 3 : 5;
    for (int i = 0; i < n; i++) {
        int s = f == FONT_SANS_BOLD ? bold[i].sp : sans[i].sp;
        float dd = fabsf(logf(sp / s));
        if (dd < bd) { bd = dd; best = f == FONT_SANS_BOLD ? bold[i].id : sans[i].id; }
    }
    return best;
}

static fig_text_style_t compat(gfx_font f, float px)
{
    init();
    // the em of a font whose ascent + descent is px (near enough for picking the optical size from one instance,
    // then exactly from the one picked)
    font_t *ref = font_of(f == FONT_MONO ? TF_MONO : TF_GSF_W500_WD110_OP15);
    float em = ref ? px * ref->upem / (float)(ref->ascent + ref->descent) : px;
    int id = compat_font(f, em);
    font_t *ff = font_of(id);
    if (ff) em = px * ff->upem / (float)(ff->ascent + ff->descent);
    return (fig_text_style_t){ (uint8_t)id, em, px, 0 };
}

float gfx_text_width(gfx_font f, float px, const char *s)
{
    fig_text_style_t st = compat(f, px);
    return fig_text_width(&st, s);
}

void gfx_text(gfx_font f, float px, float x, float y, const char *s, fig_color_t c, float a)
{
    fig_text_style_t st = compat(f, px);
    fig_text_draw(&st, x, y, s, c, a);
}

int gfx_text_box(gfx_font f, float px, float cx, float y, float w, int maxLines, float lineH, const char *s, fig_color_t c,
                 float a)
{
    fig_text_style_t st = compat(f, px);
    st.line = lineH;
    fig_text_line_t lines[8];
    fig_text_box_t box = { cx - w / 2, cx + w / 2, NULL, NULL, maxLines };
    int n = fig_text_wrap(&st, s, y, &box, lines, 8);
    float base = y + fig_text_ascent(&st);
    for (int i = 0; i < n; i++) {
        float lx = align_x(&lines[i], FIG_TEXT_CENTER), ly = base + i * lineH;
        float lw = fig_text_draw_n(&st, lx, ly, lines[i].s, lines[i].n, c, a);
        if (lines[i].ellipsis) fig_text_draw(&st, lx + lw, ly, ELLIPSIS, c, a);
    }
    return n;
}
