// Glyphs kept in flash, and drawing them (glyphs.h).
//
// The partition: a header (4 KB), the table (GSLOTS × 8 bytes, open addressing), then the glyphs one after another. A
// glyph is written first and its slot last, so a power cut leaves at most a glyph nobody points at. Nothing is ever
// rewritten: when the table or the space runs out the store starts again (which takes a build's worth of new sizes).
#include "glyphs.h"

#if GFX_BANDS
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#ifndef HOST
#include "esp_partition.h"
#endif

static const char *TAG = "glyphs";

#define GSLOTS 8192
#define GPROBE 48
#define SECTOR 4096
#define TAB_AT SECTOR
#define DATA_AT (SECTOR + GSLOTS * 8)
#define MAGIC 0x31594C47u              // "GLY1"
#define FORMAT 4                       // the rows' code, the gamma, the icons' rasteriser: a change makes the store again

typedef struct { uint32_t magic, format, fonts, w; } head_t;
#define HDR(ns) (offsetof(ghdr_t, at) + (size_t)(ns) * 2)   // a glyph's header and its ns rows' places: then the rows

static const uint8_t *base;            // the partition, mapped
static size_t size, tail;              // its bytes; where the next glyph goes
static size_t clean;                   // erased from tail up to here
static int count, added;
static bool full;
static uint32_t fonts_now;

#ifdef HOST
static uint8_t *flash_;
static bool map_open(void)
{
    size = 2 * 1024 * 1024;
    flash_ = malloc(size);
    if (!flash_) return false;
    memset(flash_, 0xFF, size);
    const char *f = getenv("FIGOS_GLYPHS_IN");                          // a store made by an earlier run
    FILE *in = f ? fopen(f, "rb") : NULL;
    if (in) { size_t n = fread(flash_, 1, size, in); (void)n; fclose(in); }
    base = flash_;
    return true;
}
static bool put(size_t at, const void *p, size_t n) { const uint8_t *s = p; for (size_t i = 0; i < n; i++) flash_[at + i] &= s[i]; return true; }
static bool wipe(size_t at, size_t n) { memset(flash_ + at, 0xFF, n); return true; }
void glyphs_save(const char *path)                                    // the store as a partition image (tools/board flashes it)
{
    FILE *o = base ? fopen(path, "wb") : NULL;
    if (!o) return;
    fwrite(flash_, 1, (tail + SECTOR - 1) / SECTOR * SECTOR, o);
    fclose(o);
}
#else
static const esp_partition_t *part;
static bool map_open(void)
{
    part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, "glyphs");
    if (!part) return false;
    esp_partition_mmap_handle_t h;
    const void *p;
    esp_err_t e = esp_partition_mmap(part, 0, part->size, ESP_PARTITION_MMAP_DATA, &p, &h);
    if (e != ESP_OK) { ESP_LOGE(TAG, "can't map the partition: %s", esp_err_to_name(e)); return false; }
    base = p; size = part->size;
    return true;
}
static bool put(size_t at, const void *p, size_t n) { return esp_partition_write(part, at, p, n) == ESP_OK; }
static bool wipe(size_t at, size_t n) { return esp_partition_erase_range(part, at, n) == ESP_OK; }
#endif

// ----- the table -----

static inline uint32_t mix(uint64_t k)
{
    uint32_t a = (uint32_t)k * 0x9E3779B1u ^ (uint32_t)(k >> 32) * 0x85EBCA77u;
    a ^= a >> 15; a *= 0xC2B2AE3Du; a ^= a >> 13;
    return a;
}
static inline const uint32_t *slot(int i) { return (const uint32_t *)(const void *)(base + TAB_AT) + 2 * (i & (GSLOTS - 1)); }
// a slot: the key's low 32 bits, then its high 8 over the glyph's place (24 bits, 4-byte units); 0xFFFFFFFF twice: free
static bool slot_free(const uint32_t *s) { return s[0] == 0xFFFFFFFFu && s[1] == 0xFFFFFFFFu; }

static bool start(void)                // an empty store
{
    head_t h = { MAGIC, FORMAT, fonts_now, FIG_W };
    if (!wipe(0, DATA_AT) || !put(0, &h, sizeof h)) { ESP_LOGE(TAG, "can't write the partition"); base = NULL; return false; }
    tail = clean = DATA_AT; count = 0; full = false;
    return true;
}

bool glyphs_open(uint32_t fonts_id)
{
    if (base) return true;
    fonts_now = fonts_id;
    if (!map_open()) { ESP_LOGE(TAG, "no \"glyphs\" partition: no text"); return false; }
    const head_t *h = (const head_t *)(const void *)base;
    if (h->magic != MAGIC || h->format != FORMAT || h->fonts != fonts_id || h->w != FIG_W) {
        ESP_LOGI(TAG, "other fonts, or a new partition: starting again");
        return start();
    }
    size_t end = DATA_AT;
    for (int i = 0; i < GSLOTS; i++) {
        const uint32_t *s = slot(i);
        if (slot_free(s)) continue;
        count++;
        size_t at = (size_t)(s[1] & 0xFFFFFF) * 4;
        if (at < DATA_AT || at + sizeof(ghdr_t) > size) continue;       // (nothing to draw, or torn)
        size_t e = at + ((const ghdr_t *)(const void *)(base + at))->len;
        if (e > end && e <= size) end = e;
    }
    tail = (end + 3) & ~(size_t)3;
    clean = (tail + SECTOR - 1) / SECTOR * SECTOR;
    for (size_t i = tail; i < clean; i++) if (base[i] != 0xFF) { tail = clean; break; }   // a glyph cut short: past it
    ESP_LOGI(TAG, "%d glyphs in %u KB", count, (unsigned)((tail - DATA_AT) / 1024));
    return true;
}

const ghdr_t *glyphs_at(gref_t r) { return r && r != GREF_NONE ? (const ghdr_t *)(const void *)(base + (size_t)r * 4) : NULL; }

gref_t glyphs_find(uint64_t key)
{
    if (!base) return GREF_NONE;
    uint32_t h = mix(key), lo = (uint32_t)key, hi = (uint32_t)(key >> 32);
    for (int i = 0; i < GPROBE; i++) {
        const uint32_t *s = slot((int)(h + i));
        if (slot_free(s)) return GREF_NONE;
        if (s[0] != lo || s[1] >> 24 != hi) continue;
        gref_t r = s[1] & 0xFFFFFF;
        if (!r) return 0;
        if ((size_t)r * 4 + sizeof(ghdr_t) <= size && glyphs_at(r)->key == h) return r;
    }
    return GREF_NONE;
}

// ----- the rows: runs of nothing, runs of all, and what's between -----

/// Row by row: 0x00…0x3F: t + 1 clear pixels; 0x40…0x7F: t − 0x3F full ones; 0x80…0xFF: t − 0x7F bytes of coverage follow.
static size_t encode(const uint8_t *r, int w, uint8_t *out)
{
    size_t n = 0;
    for (int x = 0; x < w;) {
        int k = 1;
        if (r[x] == 0 || r[x] == 255) {
            while (x + k < w && k < 64 && r[x + k] == r[x]) k++;
            out[n++] = (uint8_t)((r[x] ? 0x40 : 0) + k - 1);
        } else {
            while (x + k < w && k < 128 && !(r[x + k] == 0 || r[x + k] == 255)) k++;
            out[n++] = (uint8_t)(0x80 + k - 1);
            memcpy(out + n, r + x, k); n += k;
        }
        x += k;
    }
    return n;
}

// the glyph being written: its rows go to flash as they come, its header and slot last
static struct {
    uint64_t key;
    ghdr_t *g;                         // the header and the rows' places
    int slot, y, n;                    // rows in; bytes waiting in buf
    size_t rows, at;                   // bytes of rows on flash, and where the next go
    bool ok;
    uint8_t buf[1024];
} *nw;

static bool room(size_t end)           // erased up to end
{
    if (end > size) { full = true; return false; }
    while (clean < end) { if (!wipe(clean, SECTOR)) return false; clean += SECTOR; }
    return true;
}
static void spill(void)
{
    if (nw->n && nw->ok) nw->ok = room(nw->at + (size_t)nw->n) && put(nw->at, nw->buf, (size_t)nw->n);
    nw->at += (size_t)nw->n; nw->n = 0;
}

bool glyphs_new(uint64_t key, int w, int h, int ox, int oy)
{
    if (!base || full) return false;
    const uint32_t hs = mix(key);
    int at = -1;
    for (int i = 0; i < GPROBE && at < 0; i++) if (slot_free(slot((int)(hs + i)))) at = (int)(hs + i) & (GSLOTS - 1);
    if (at < 0 || count > GSLOTS * 7 / 8) { full = true; return false; }
    if (w <= 0 || h <= 0 || w > GLYPH_MAX_W || h > 1024) w = h = 0;
    const int ns = (h + 7) / 8;
    if (!nw && !(nw = heap_caps_malloc(sizeof *nw, MALLOC_CAP_8BIT))) return false;
    ghdr_t *g = heap_caps_malloc(sizeof *g + (size_t)ns * 2, MALLOC_CAP_8BIT);
    if (!g) return false;
    *g = (ghdr_t){ hs, 0, (int16_t)w, (int16_t)h, (int16_t)ox, (int16_t)oy };
    nw->key = key; nw->g = g; nw->slot = at; nw->y = nw->n = 0; nw->rows = 0; nw->at = tail + HDR(ns); nw->ok = true;
    return true;
}

void glyphs_rows(const uint8_t *px, int n)
{
    const int w = nw->g->w;
    for (; n > 0 && nw->y < nw->g->h; n--, nw->y++, px += w) {
        if (nw->n + w + w / 2 + 2 > (int)sizeof nw->buf) spill();
        if (!(nw->y & 7)) nw->g->at[nw->y / 8] = (uint16_t)nw->rows;
        size_t k = encode(px, w, nw->buf + nw->n);
        nw->n += (int)k; nw->rows += k;
    }
}

gref_t glyphs_done(void)
{
    ghdr_t *g = nw->g;
    const size_t hb = HDR((g->h + 7) / 8), len = hb + nw->rows, at = tail;
    gref_t r = 0;
    if (g->w) {
        spill();
        if (len > 0xFFFF || nw->y < g->h) nw->ok = false;
        g->len = (uint16_t)len;
        tail = (tail + len + 3) & ~(size_t)3;                  // (what a failed write left there isn't used again)
        nw->ok = nw->ok && put(at, g, hb);
        r = (gref_t)(at / 4);
    }
    heap_caps_free(g); nw->g = NULL;
    if (tail > size) tail = size;
    const uint32_t s[2] = { (uint32_t)nw->key, (uint32_t)(nw->key >> 32) << 24 | r };
    if (!nw->ok || !put(TAB_AT + (size_t)nw->slot * 8, s, 8)) return GREF_NONE;
    count++; added++;
    return r;
}

bool glyphs_frame(void)
{
    if (!full || !base) return false;
    ESP_LOGW(TAG, "full (%d glyphs, %u KB): starting again", count, (unsigned)((tail - DATA_AT) / 1024));
    start();
    return true;
}
void glyphs_stats(int *n, int *bytes, int *add) { if (n) *n = count; if (bytes) *bytes = base ? (int)(tail - DATA_AT) : 0; if (add) *add = added; }

static const uint8_t *row_at(const ghdr_t *g, int y)
{
    const uint8_t *p = (const uint8_t *)&g->at[(g->h + 7) / 8] + g->at[y / 8];
    for (int n = y & 7; n; n--) {
        for (int x = 0; x < g->w;) {
            int t = *p++;
            if (t < 0x80) x += (t & 63) + 1; else { x += t - 0x7F; p += t - 0x7F; }
        }
    }
    return p;
}
/// A row's coverage in full; returns the next row.
static const uint8_t *row_out(const uint8_t *p, int w, uint8_t *o)
{
    for (int x = 0; x < w;) {
        int t = *p++, n;
        if (t < 0x80) { n = (t & 63) + 1; memset(o + x, t & 0x40 ? 255 : 0, n); }
        else { n = t - 0x7F; memcpy(o + x, p, n); p += n; }
        x += n;
    }
    return p;
}

/// The same for its columns [lo, hi) alone, at o[lo…hi).
static const uint8_t *row_part(const uint8_t *p, int w, uint8_t *o, int lo, int hi)
{
    for (int x = 0; x < w;) {
        const int t = *p++, n = t < 0x80 ? (t & 63) + 1 : t - 0x7F;
        const int a = x > lo ? x : lo, b = x + n < hi ? x + n : hi;
        if (t < 0x80) { if (a < b) memset(o + a, t & 0x40 ? 255 : 0, b - a); }
        else { if (a < b) memcpy(o + a, p + (a - x), b - a); p += n; }
        x += n;
    }
    return p;
}

#ifdef HOST
void glyphs_pixels(gref_t r, uint8_t *o)                               // the bitmap back (the harness's text checks)
{
    const ghdr_t *g = glyphs_at(r);
    if (!g) return;
    const uint8_t *p = row_at(g, 0);
    for (int y = 0; y < g->h; y++) p = row_out(p, g->w, o + y * g->w);
}
#endif

// ----- drawing -----

typedef struct { int r, g, b; } ink_t;
static inline ink_t ink(uint32_t c) { return (ink_t){ (int)(c >> 16 & 255), (int)(c >> 8 & 255), (int)(c & 255) }; }

// gfx_cov_row's blend, one multiplication a channel: p + ((c − p) · k + 128) / 256 is (p · (256 − k) + c · k + 128) / 256
static inline void mix_px(uint8_t *p, ink_t c, int k)
{
    p[0] = (uint8_t)(p[0] + (((c.r - p[0]) * k + 128) >> 8));
    p[1] = (uint8_t)(p[1] + (((c.g - p[1]) * k + 128) >> 8));
    p[2] = (uint8_t)(p[2] + (((c.b - p[2]) * k + 128) >> 8));
}

/// One row from its code, its column 0 at x; returns the next row.
static const uint8_t *row_draw(const uint8_t *p, int w, int x, int y, ink_t c, int alpha)
{
    const int x0 = dl_tgt.x0, x1 = dl_tgt.x1, end = x + w;
    while (x < end) {
        int t = *p++;
        if (t < 0x40) { x += t + 1; continue; }
        if (t < 0x80) {
            int n = t - 0x3F, a = x < x0 ? x0 : x, b = x + n > x1 ? x1 : x + n;
            x += n;
            if (a >= b) continue;
            uint8_t *d = dl_at(a, y);
            if (alpha >= 256) for (; a < b; a++, d += 3) { d[0] = (uint8_t)c.r; d[1] = (uint8_t)c.g; d[2] = (uint8_t)c.b; }
            else for (; a < b; a++, d += 3) mix_px(d, c, alpha);
        } else {
            int n = t - 0x7F, a = x < x0 ? x0 : x, b = x + n > x1 ? x1 : x + n;
            const uint8_t *s = p + (a - x);
            x += n; p += n;
            if (a >= b) continue;
            uint8_t *d = dl_at(a, y);
            for (; a < b; a++, d += 3) { int v = *s++; mix_px(d, c, ((v + (v >> 7)) * alpha) >> 8); }
        }
    }
    return p;
}

typedef struct { uint32_t rgb; int16_t alpha, n; gpos_t g[]; } run_op;
static void x_run(const void *v)
{
    const run_op *o = v;
    const ink_t c = ink(o->rgb);
    for (int i = 0; i < o->n; i++) {
        const ghdr_t *g = glyphs_at(o->g[i].g);
        int y0 = o->g[i].y + g->oy, y1 = y0 + g->h, x = o->g[i].x + g->ox;
        int a = y0 < dl_tgt.y0 ? dl_tgt.y0 : y0, b = y1 > dl_tgt.y1 ? dl_tgt.y1 : y1;
        if (a >= b || x >= dl_tgt.x1 || x + g->w <= dl_tgt.x0) continue;
        const uint8_t *p = row_at(g, a - y0);
        const int w = g->w;
        for (int y = a; y < b; y++) p = row_draw(p, w, x, y, c, o->alpha);
    }
}

void glyphs_draw(const gpos_t *g, int n, int dx, int dy, uint32_t rgb, int alpha, const int16_t box[4])
{
    if (alpha <= 0 || !base) return;
    int bx[4] = { 1 << 14, 1 << 14, -(1 << 14), -(1 << 14) }, m = 0;
    for (int i = 0; i < n; i++) {
        if (!g[i].g) continue;
        m++;
        if (box) continue;
        const ghdr_t *h = glyphs_at(g[i].g);
        int x = g[i].x + h->ox, y = g[i].y + h->oy;
        if (x < bx[0]) bx[0] = x;
        if (y < bx[1]) bx[1] = y;
        if (x + h->w > bx[2]) bx[2] = x + h->w;
        if (y + h->h > bx[3]) bx[3] = y + h->h;
    }
    if (!m) return;
    if (box) for (int i = 0; i < 4; i++) bx[i] = box[i];
    run_op *o = dl_add(x_run, sizeof *o + m * sizeof(gpos_t), DL_TEXT, bx[0] + dx, bx[1] + dy, bx[2] + dx, bx[3] + dy);
    if (!o) return;
    o->rgb = rgb; o->alpha = (int16_t)(alpha > 256 ? 256 : alpha); o->n = (int16_t)m;
    for (int i = 0, k = 0; i < n; i++) if (g[i].g) o->g[k++] = (gpos_t){ g[i].g, (int16_t)(g[i].x + dx), (int16_t)(g[i].y + dy) };
}

// scaled: each glyph bilinear from its rest size, in 16.16
typedef struct { gref_t g; int32_t x, y; } sgl_t;                // where its bitmap's top left lands
typedef struct { uint32_t rgb; int16_t alpha, n; int32_t k, step; sgl_t g[]; } scaled_op;
static uint8_t two[2][GLYPH_MAX_W + 4];                         // two of its rows, a clear pixel each side

static void x_scaled(const void *v)
{
    const scaled_op *o = v;
    const ink_t c = ink(o->rgb);
    const int32_t step = o->step;
    for (int i = 0; i < o->n; i++) {
        const sgl_t *q = &o->g[i];
        const ghdr_t *g = glyphs_at(q->g);
        const int W = g->w, H = g->h;
        int x0 = q->x >> 16, y0 = q->y >> 16;
        int x1 = (int)((q->x + (int64_t)W * o->k + 65535) >> 16), y1 = (int)((q->y + (int64_t)H * o->k + 65535) >> 16);
        if (x0 < dl_tgt.x0) x0 = dl_tgt.x0;
        if (y0 < dl_tgt.y0) y0 = dl_tgt.y0;
        if (x1 > dl_tgt.x1) x1 = dl_tgt.x1;
        if (y1 > dl_tgt.y1) y1 = dl_tgt.y1;
        if (x0 >= x1 || y0 >= y1) continue;
        // the source of a pixel's centre: s = (d + ½ − origin) / k − ½
        const int32_t sx0 = (int32_t)(((int64_t)((x0 << 16) + 32768 - q->x) * step) >> 16) - 32768;
        int32_t sy = (int32_t)(((int64_t)((y0 << 16) + 32768 - q->y) * step) >> 16) - 32768;
        // of a row only the columns these pixels read are written: [lo, hi), from −1 (the clear pixel before it) to W + 1
        int lo = sx0 >> 16, hi = (int)((sx0 + (int64_t)(x1 - 1 - x0) * step) >> 16) + 2;
        if (lo < -1) lo = -1;
        if (hi > W + 1) hi = W + 1;
        if (lo >= hi) continue;
        const int in0 = lo < 0 ? 0 : lo, in1 = hi > W ? W : hi;
        uint8_t *A = two[0] + 1, *B = two[1] + 1;                // rows `have` and the next
        A[-1] = B[-1] = A[W] = B[W] = 0;
        int have = -100;
        const uint8_t *p = NULL; int pr = -1;                    // the code of row pr
        for (int y = y0; y < y1; y++, sy += step) {
            int r = sy >> 16, fy = sy >> 8 & 255;
            if (r < -1 || r >= H) continue;
            if (r != have) {
                for (int j = 0; j < 2; j++) {
                    const int want = r + j;
                    if (j == 0 && want == have + 1 && have > -100) { uint8_t *t = A; A = B; B = t; continue; }
                    uint8_t *b = j ? B : A;
                    if (want < 0 || want >= H) { memset(b + lo, 0, hi - lo); continue; }
                    if (pr != want) { p = row_at(g, want); pr = want; }
                    p = row_part(p, W, b, in0, in1); pr++;
                }
                have = r;
            }
            const uint8_t *r0 = A, *r1 = B;
            uint8_t *d = dl_at(x0, y);
            int32_t sx = sx0;
            for (int x = x0; x < x1; x++, sx += step, d += 3) {
                int s = sx >> 16;
                if (s < -1 || s >= W) continue;
                int a00 = r0[s], a01 = r0[s + 1], a10 = r1[s], a11 = r1[s + 1], cv;
                if (!(a00 | a01 | a10 | a11)) continue;
                if ((a00 & a01 & a10 & a11) == 255) cv = 255;
                else {
                    int fx = sx >> 8 & 255;
                    int t = a00 * (256 - fx) + a01 * fx, b = a10 * (256 - fx) + a11 * fx;
                    cv = (t * (256 - fy) + b * fy + (1 << 15)) >> 16;
                }
                int k = ((cv + (cv >> 7)) * o->alpha) >> 8;
                if (k) mix_px(d, c, k);
            }
        }
    }
}

void glyphs_draw_scaled(const gpos_t *g, int n, float x, float y, float k, uint32_t rgb, int alpha, const int16_t box[4])
{
    if (alpha <= 0 || !base || !(k > 0.01f) || !(k < 64)) return;
    float b0 = 1e6f, b1 = 1e6f, b2 = -1e6f, b3 = -1e6f;
    int m = 0;
    for (int i = 0; i < n; i++) {
        if (!g[i].g) continue;
        m++;
        if (box) continue;
        const ghdr_t *h = glyphs_at(g[i].g);
        int gx = g[i].x + h->ox, gy = g[i].y + h->oy;
        b0 = fminf(b0, gx); b1 = fminf(b1, gy); b2 = fmaxf(b2, gx + h->w); b3 = fmaxf(b3, gy + h->h);
    }
    if (!m) return;
    if (box) { b0 = box[0]; b1 = box[1]; b2 = box[2]; b3 = box[3]; }
    b0 = x + b0 * k; b1 = y + b1 * k; b2 = x + b2 * k; b3 = y + b3 * k;
    if (!(b0 < FIG_W) || !(b1 < FIG_H) || !(b2 > 0) || !(b3 > 0) || !(b0 > -16000) || !(b1 > -16000) || !(b2 < 16000) || !(b3 < 16000)) return;
    scaled_op *o = dl_add(x_scaled, sizeof *o + m * sizeof(sgl_t), DL_TEXT, (int)floorf(b0), (int)floorf(b1), (int)ceilf(b2) + 1, (int)ceilf(b3) + 1);
    if (!o) return;
    const int32_t X = (int32_t)lroundf(x * 65536), Y = (int32_t)lroundf(y * 65536), K = (int32_t)lroundf(k * 65536);
    o->rgb = rgb; o->alpha = (int16_t)(alpha > 256 ? 256 : alpha); o->n = (int16_t)m; o->k = K; o->step = (int32_t)lroundf(65536 / k);
    for (int i = 0, j = 0; i < n; i++) if (g[i].g) {
        const ghdr_t *h = glyphs_at(g[i].g);
        o->g[j++] = (sgl_t){ g[i].g, X + (g[i].x + h->ox) * K, Y + (g[i].y + h->oy) * K };
    }
}

// turned: the inverse of (cos, sin)·k over the glyph's box, bilinear from its rest size decoded whole
typedef struct { gref_t g; int32_t x, y; int32_t c, s; int16_t b[4]; } tgl_t;          // origin 16.16; the inverse's (cos, sin)/k 16.16; its box
typedef struct { uint32_t rgb; int16_t alpha, n; tgl_t g[]; } turned_op;
static uint8_t *whole; static size_t whole_n;

static void x_turned(const void *v)
{
    const turned_op *o = v;
    const ink_t c = ink(o->rgb);
    for (int i = 0; i < o->n; i++) {
        const tgl_t *q = &o->g[i];
        int x0 = q->b[0] > dl_tgt.x0 ? q->b[0] : dl_tgt.x0, y0 = q->b[1] > dl_tgt.y0 ? q->b[1] : dl_tgt.y0;
        int x1 = q->b[2] < dl_tgt.x1 ? q->b[2] : dl_tgt.x1, y1 = q->b[3] < dl_tgt.y1 ? q->b[3] : dl_tgt.y1;
        if (x0 >= x1 || y0 >= y1) continue;
        const ghdr_t *g = glyphs_at(q->g);
        const int W = g->w, H = g->h, st = W + 2;
        size_t need = (size_t)st * (H + 2);
        if (need > whole_n) {
            heap_caps_free(whole);
            whole = heap_caps_malloc(need, MALLOC_CAP_8BIT); whole_n = whole ? need : 0;
            if (!whole) return;
        }
        memset(whole, 0, need);
        const uint8_t *p = row_at(g, 0);
        for (int y = 0; y < H; y++) p = row_out(p, W, whole + (y + 1) * st + 1);
        // u = (dx·c + dy·s) − ox − ½, v = (dy·c − dx·s) − oy − ½, from the origin to the pixel's centre
        const int32_t dx = (x0 << 16) + 32768 - q->x;
        for (int y = y0; y < y1; y++) {
            const int32_t dy = (y << 16) + 32768 - q->y;
            int32_t u = (int32_t)(((int64_t)dx * q->c + (int64_t)dy * q->s) >> 16) - (g->ox << 16) - 32768 + 65536;    // (+ 1: the clear edge)
            int32_t w = (int32_t)(((int64_t)dy * q->c - (int64_t)dx * q->s) >> 16) - (g->oy << 16) - 32768 + 65536;
            uint8_t *d = dl_at(x0, y);
            for (int x = x0; x < x1; x++, u += q->c, w -= q->s, d += 3) {
                int su = u >> 16, sw = w >> 16;
                if ((unsigned)su > (unsigned)W || (unsigned)sw > (unsigned)H) continue;
                const uint8_t *r0 = whole + sw * st + su, *r1 = r0 + st;
                int a00 = r0[0], a01 = r0[1], a10 = r1[0], a11 = r1[1], cv;
                if (!(a00 | a01 | a10 | a11)) continue;
                int fx = u >> 8 & 255, fy = w >> 8 & 255;
                int t = a00 * (256 - fx) + a01 * fx, b = a10 * (256 - fx) + a11 * fx;
                cv = (t * (256 - fy) + b * fy + (1 << 15)) >> 16;
                int k = ((cv + (cv >> 7)) * o->alpha) >> 8;
                if (k) mix_px(d, c, k);
            }
        }
    }
}

void glyphs_draw_turned(const gturn_t *g, int n, float k, uint32_t rgb, int alpha)
{
    if (alpha <= 0 || !base || !(k > 0.01f) || n <= 0) return;
    int16_t (*bx)[4] = alloca(sizeof(int16_t[4]) * n);
    int u[4] = { FIG_W, FIG_H, 0, 0 }, m = 0;
    for (int i = 0; i < n; i++) {
        const ghdr_t *h = glyphs_at(g[i].g);
        bx[i][0] = bx[i][2] = 0;
        if (!h || !(fabsf(g[i].x) < 4000) || !(fabsf(g[i].y) < 4000)) continue;
        float cx = (h->ox + h->w * 0.5f) * k, cy = (h->oy + h->h * 0.5f) * k, hw = h->w * 0.5f * k + 1, hh = h->h * 0.5f * k + 1;
        float mx = g[i].x + cx * g[i].c - cy * g[i].s, my = g[i].y + cx * g[i].s + cy * g[i].c;
        float ex = hw * fabsf(g[i].c) + hh * fabsf(g[i].s), ey = hw * fabsf(g[i].s) + hh * fabsf(g[i].c);
        int b[4] = { (int)floorf(mx - ex), (int)floorf(my - ey), (int)ceilf(mx + ex), (int)ceilf(my + ey) };
        if (b[0] >= FIG_W || b[1] >= FIG_H || b[2] <= 0 || b[3] <= 0) continue;
        for (int j = 0; j < 4; j++) bx[i][j] = (int16_t)b[j];
        if (b[0] < u[0]) u[0] = b[0];
        if (b[1] < u[1]) u[1] = b[1];
        if (b[2] > u[2]) u[2] = b[2];
        if (b[3] > u[3]) u[3] = b[3];
        m++;
    }
    if (!m) return;
    turned_op *o = dl_add(x_turned, sizeof *o + m * sizeof(tgl_t), DL_FRAME, u[0], u[1], u[2], u[3]);
    if (!o) return;
    o->rgb = rgb; o->alpha = (int16_t)(alpha > 256 ? 256 : alpha); o->n = (int16_t)m;
    const float ik = 65536 / k;
    for (int i = 0, j = 0; i < n; i++) if (bx[i][0] < bx[i][2])
        { tgl_t *t = &o->g[j++]; *t = (tgl_t){ g[i].g, (int32_t)lroundf(g[i].x * 65536), (int32_t)lroundf(g[i].y * 65536),
                                               (int32_t)lroundf(g[i].c * ik), (int32_t)lroundf(g[i].s * ik) }; memcpy(t->b, bx[i], sizeof t->b); }
}
#endif
