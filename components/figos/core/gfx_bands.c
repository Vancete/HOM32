// The frame as a list of operations, drawn in bands (dl.h; design/os/esp32-c6.md): gfx.c's part on a board with no PSRAM.
#include "fig_os.h"
#include "gfx.h"
#include "dl.h"

#if GFX_BANDS
#include "shapes.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "board.h"
#include "console.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_rom_crc.h"
#include "esp_task_wdt.h"
#include "esp_timer.h"
#include "mbedtls/base64.h"
#include "shot_codec.h"

static const char *TAG = "gfx";

typedef struct { int x0, y0, x1, y1; } box_t;

// ----- the list -----

typedef struct {
    dl_fn fn;
    uint32_t hash;                     // of the function, the clip and the arguments; bit 0: a screen's moving part
    int16_t x0, y0, x1, y1;            // everything it draws is in here (already clipped)
    uint16_t len;                      // bytes, this header included
    uint8_t clip;                      // its clip in clips[] (0: none)
    uint8_t solid;
} op_t;
typedef struct { uint32_t hash; int16_t x0, y0, x1, y1; } last_t;   // an operation of the last frame: enough to compare

#define ALIGN sizeof(void *)
#ifndef DL_ARENA
#define DL_ARENA (20 * 1024 * (sizeof(void *) / 4))
#endif
#define DL_SCRATCH 2048                // the arena's tail: where an operation that didn't fit is written, to be hashed
#define DL_OPS 640
#define DL_CLIPS 96
static uint8_t *arena;
static size_t used;
static uint16_t *at_;                  // each operation's place in the arena, in ALIGN units
static int nops;
static last_t *last;
static int nlast;
static dl_clip_t *clips;
static uint32_t *clip_h;
static int nclips;
static op_t *pend;                     // the operation just added: hashed when the next one comes
static uint32_t pend_salt;
static uint32_t frame_hash, still_hash, still_last;      // all of it; without the moving part
static bool overflow;                  // the list didn't fit: this frame is drawn in windows (gfx_again)
static bool any_solid;

static bool all = true;                // the panel's content isn't known: send everything
static bool moving;                    // recording a screen's moving part
static int mb_now[FIG_MOVING_MAX][4], mb_last[FIG_MOVING_MAX][4], nmb, nmb_last;   // its boxes, panel px
static const void *mb_who, *mb_who_last;
static bool boxed;                     // only the moving part changed: only in its boxes

static int win0, win1 = FIG_H;         // the rows being recorded (a window, after an overflow)
static bool windowed;
static uint32_t over_hash; static bool over_valid;       // the last overflowing frame's hash: the panel shows it

// ----- the clips asked for while recording -----

static bool fc_on;
static box_t fc;
static box_t fc_req;
static int cov_y0, cov_y1 = FIG_H, cov_ry0, cov_ry1 = FIG_REF_H;

uint32_t dl_hash(uint32_t h, const void *p, size_t n)
{
    const uint8_t *b = p;
    for (; n >= 4; n -= 4, b += 4) { uint32_t w; memcpy(&w, b, 4); h = (h ^ w) * 16777619u; h ^= h >> 15; }
    for (; n; n--, b++) h = (h ^ *b) * 16777619u;
    return h;
}

static void finish(void)
{
    op_t *o = pend;
    if (!o) return;
    pend = NULL;
    uint32_t h = dl_hash(2166136261u ^ clip_h[o->clip] ^ pend_salt, (const uint8_t *)o + sizeof *o, o->len - sizeof *o);
    uint32_t f = (uint32_t)(uintptr_t)o->fn;
    h = (h ^ f) * 16777619u; h ^= h >> 15;
    o->hash = (h & ~1u) | (o->hash & 1);
    frame_hash = dl_hash(frame_hash ^ o->hash, &o->x0, 8);
    if (!(o->hash & 1)) still_hash = dl_hash(still_hash ^ o->hash, &o->x0, 8);
}

static int clip_index(const dl_clip_t *c)
{
    for (int i = nclips - 1; i > 0 && i > nclips - 8; i--) if (!memcmp(&clips[i], c, sizeof *c)) return i;
    if (nclips >= DL_CLIPS) return -1;
    clips[nclips] = *c;
    uint32_t h = dl_hash(2166136261u, c, offsetof(dl_clip_t, rx0));
    if (c->rx0 && c->ry1 > c->ry0) {                  // (the rows' arrays are the caller's: by what they hold)
        h = dl_hash(h, c->rx0, (size_t)(c->ry1 - c->ry0) * 2);
        h = dl_hash(h, c->rx1, (size_t)(c->ry1 - c->ry0) * 2);
    }
    clip_h[nclips] = h ^ c->round;
    return nclips++;
}

void *dl_add(dl_fn fn, size_t size, int kind, int x0, int y0, int x1, int y1)
{
    if (!arena) return NULL;
    finish();
    dl_clip_t c;
    memset(&c, 0, sizeof c);
    if (kind == DL_SHAPE) shape__clip_now(&c);
    else {
        c.x1 = FIG_W; c.y1 = FIG_H;
        if (fc_on) { c.x0 = (int16_t)fc.x0; c.y0 = (int16_t)fc.y0; c.x1 = (int16_t)fc.x1; c.y1 = (int16_t)fc.y1; }
        if (kind == DL_TEXT) { if (c.y0 < cov_y0) c.y0 = (int16_t)cov_y0; if (c.y1 > cov_y1) c.y1 = (int16_t)cov_y1; }
    }
    bool cut = c.round || c.rx0;
    if (x0 < c.x0) { x0 = c.x0; cut |= c.x0 > 0; }
    if (y0 < c.y0) { y0 = c.y0; cut |= c.y0 > 0; }
    if (x1 > c.x1) { x1 = c.x1; cut |= c.x1 < FIG_W; }
    if (y1 > c.y1) { y1 = c.y1; cut |= c.y1 < FIG_H; }
    if (c.rx0) { if (y0 < c.ry0) y0 = c.ry0; if (y1 > c.ry1) y1 = c.ry1; }
    if (windowed) { if (y0 < win0 && y1 <= win0) return NULL; if (y0 >= win1) return NULL; }
    if (x0 >= x1 || y0 >= y1) return NULL;
    size = (size + ALIGN - 1) & ~(ALIGN - 1);
    size_t len = sizeof(op_t) + size;
    int ci = cut ? clip_index(&c) : 0;
    op_t *o;
    bool over = overflow || ci < 0 || nops >= DL_OPS || used + len > DL_ARENA - DL_SCRATCH;
    if (over) {
        overflow = true;
        if (windowed) return NULL;                    // (this window is recorded again, smaller)
        if (len > DL_SCRATCH) { frame_hash ^= (uint32_t)esp_timer_get_time(); return NULL; }   // (can't be hashed: changed)
        o = (op_t *)(void *)(arena + DL_ARENA - DL_SCRATCH);
    } else {
        o = (op_t *)(void *)(arena + used);
        at_[nops++] = (uint16_t)(used / ALIGN);
        used += len;
    }
    *o = (op_t){ fn, moving, (int16_t)x0, (int16_t)y0, (int16_t)x1, (int16_t)y1, (uint16_t)len, (uint8_t)(ci < 0 ? 0 : ci), 0 };
    void *args = (uint8_t *)o + sizeof *o;
    memset(args, 0, size);
    pend = o; pend_salt = 0;
    return args;
}
void dl_solid(void) { if (pend) { pend->solid = 1; any_solid = true; } }
void dl_salt(uint32_t h) { pend_salt = pend_salt * 16777619u ^ h; }

// ----- drawing a band: the operations that reach it, again -----

dl_tgt_t dl_tgt;
static const op_t *op_at(int i) { return (const op_t *)(const void *)(arena + (size_t)at_[i] * ALIGN); }

// `gfxprof` on the console: the time each kind of operation takes to draw (its function's address: heapwho.py's
// addr2line names it), its calls (one a band) and the pixels of its box it was asked for, since the last time.
static struct { int n, slow; int64_t rec, out, worst; } prof_f;    // the frames sent: recording them, drawing and sending
#ifndef HOST
#include "esp_cpu.h"
static struct { dl_fn fn; uint32_t n; uint64_t cyc, px; } prof[16];
static uint64_t prof_clear;
static bool prof_on;
static void prof_add(dl_fn fn, uint32_t cyc, uint32_t px)
{
    for (int i = 0; i < 16; i++) {
        if (prof[i].fn && prof[i].fn != fn) continue;
        prof[i].fn = fn; prof[i].n++; prof[i].cyc += cyc; prof[i].px += px;
        return;
    }
}
static void cmd_prof(const char *a, const char *b)
{
    prof_on = true;
    const uint32_t mhz = CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ;
    printf("@P clear %u us\n", (unsigned)(prof_clear / mhz));
    if (prof_f.n) printf("@F %d frames: %.1f ms recording, %.1f drawing and sending, the worst %.1f; %d over 50 ms\n", prof_f.n, prof_f.rec / 1000.0 / prof_f.n,
                         prof_f.out / 1000.0 / prof_f.n, prof_f.worst / 1000.0, prof_f.slow);
    memset(&prof_f, 0, sizeof prof_f);
    for (int i = 0; i < 16 && prof[i].fn; i++)
        printf("@P %08x %u us %u calls %u px\n", (unsigned)(uintptr_t)prof[i].fn, (unsigned)(prof[i].cyc / mhz), (unsigned)prof[i].n, (unsigned)prof[i].px);
    printf("@OK gfxprof\n");
    memset(prof, 0, sizeof prof); prof_clear = 0;
}
#define PROF_NOW() (prof_on ? esp_cpu_get_cycle_count() : 0)
#define PROF(t, fn) do { if (prof_on) prof_add(fn, esp_cpu_get_cycle_count() - (t), (uint32_t)((dl_tgt.x1 - dl_tgt.x0) * (dl_tgt.y1 - dl_tgt.y0))); } while (0)
#define PROF_CLEAR(t) do { if (prof_on) prof_clear += esp_cpu_get_cycle_count() - (t); } while (0)
#else
#define PROF_NOW() 0
#define PROF(t, fn) ((void)(t))
#define PROF_CLEAR(t) ((void)(t))
#endif

static void draw_band(uint8_t *out, int x0, int y0, int x1, int y1)
{
    uint32_t t0 = PROF_NOW();
    const int stride = (x1 - x0) * 3;
    int from = 0;
    if (any_solid)                                     // the last operation that covers the band whole hides the ones before it
        for (int i = nops - 1; i >= 0; i--) {
            const op_t *o = op_at(i);
            if (o->solid && !o->clip && o->x0 <= x0 && o->y0 <= y0 && o->x1 >= x1 && o->y1 >= y1 &&
                shape__covers(o->fn, (const uint8_t *)o + sizeof *o, x0, y0, x1, y1)) { from = i; break; }
        }
    memset(out, 0, (size_t)stride * (y1 - y0));
    PROF_CLEAR(t0);
    dl_tgt.fb = out - ((ptrdiff_t)y0 * stride + x0 * 3);
    dl_tgt.stride = stride;
    for (int i = from; i < nops; i++) {
        const op_t *o = op_at(i);
        if (o->x0 >= x1 || o->x1 <= x0 || o->y0 >= y1 || o->y1 <= y0) continue;
        const dl_clip_t *c = &clips[o->clip];
        dl_tgt.x0 = c->x0 > x0 ? c->x0 : x0; dl_tgt.y0 = c->y0 > y0 ? c->y0 : y0;
        dl_tgt.x1 = c->x1 < x1 ? c->x1 : x1; dl_tgt.y1 = c->y1 < y1 ? c->y1 : y1;
        if (dl_tgt.x0 >= dl_tgt.x1 || dl_tgt.y0 >= dl_tgt.y1) continue;
        dl_tgt.clip = c;
        t0 = PROF_NOW();
        o->fn((const uint8_t *)o + sizeof *o);
        PROF(t0, o->fn);
    }
}
bool gfx__raster(uint8_t *out, int x0, int y0, int x1, int y1)
{
    if (over_valid) return false;
    draw_band(out, x0, y0, x1, y1);
    return true;
}

// ----- sending: two band buffers, one drawn while the other goes out -----
//
// The order is the panel's. The C6 board's glass is mounted turned: the panel refreshes column by column, while its memory is
// written in our rows. Rows sent from the top crossed that refresh in every frame, and a movement broke along a diagonal.
// The panel can't be waited for (its tearing line reaches no pin, and it doesn't answer reads), but what is sent in columns,
// in the refresh's own direction and about as fast (a whole frame is 19 ms, a refresh 16.8), is seldom met by it, and
// breaks along one short upright line when it is. So a frame goes out as tiles, column after column, every rectangle's
// part of a column before the next one.

#ifndef BAND_LINES
#define BAND_LINES 16                  // whole rows a buffer could hold: its size
#endif
#define TILE_W 120                     // a tile's least width. Narrower follows the refresh closer, but every row starts again in
                                       //   each: at 32 the movements drew 10 % fewer frames, at 120 as many as in rows
#define BAND_BYTES (FIG_W * BAND_LINES * 3)
static uint8_t *band[2];
static int bk;

static struct { int64_t rec, diff, raster, wait, sent_px; int frames, sends, rects, bands, over; int64_t rec_max, out_max; int ops_max; size_t bytes_max; } st;
static int64_t t_begin;
volatile int64_t gfx_mark_t0, gfx_send_us, gfx_send_px, gfx_send_occ_us, gfx_begin_wait_us;
volatile int gfx_sends, gfx_te_mode;
volatile bool gfx_stats_hold;
bool gfx_stats_quiet_slow;
volatile int gfx_skipped;
bool gfx_skip_off;

static void send_tile(int x0, int y0, int x1, int y1)
{
    const int64_t a = esp_timer_get_time();
    draw_band(band[bk], x0, y0, x1, y1);
    const int64_t b = esp_timer_get_time();
    board_lcd_write(x0, y0, x1, y1, band[bk]);          // (waits for the other buffer to have gone, then returns)
    st.raster += b - a; st.wait += esp_timer_get_time() - b;
    st.bands++;
    bk ^= 1;
}

static void send_boxes(box_t *r, int n)
{
    int x0 = FIG_W, x1 = 0, tall = 2;
    for (int i = 0; i < n; i++) {
        box_t *b = &r[i];
        b->x0 &= ~1; b->y0 &= ~1; b->x1 = (b->x1 + 1) & ~1; b->y1 = (b->y1 + 1) & ~1;      // the CO5300: even windows
        if (b->x0 < 0) b->x0 = 0;
        if (b->y0 < 0) b->y0 = 0;
        if (b->x1 > FIG_W) b->x1 = FIG_W;
        if (b->y1 > FIG_H) b->y1 = FIG_H;
        if (b->x0 >= b->x1 || b->y0 >= b->y1) { b->x0 = b->x1 = 0; continue; }
        if (b->x0 < x0) x0 = b->x0;
        if (b->x1 > x1) x1 = b->x1;
        if (b->y1 - b->y0 > tall) tall = b->y1 - b->y0;
        const int64_t px = (int64_t)(b->x1 - b->x0) * (b->y1 - b->y0);
        st.sent_px += px; st.rects++; gfx_send_px += px;
    }
    int w = (BAND_BYTES / (tall * 3)) & ~3;             // one tile holds the tallest rectangle's column, when it can
    if (w < TILE_W) w = TILE_W;
    if (w > FIG_W) w = FIG_W;
    const int h = (BAND_BYTES / (w * 3)) & ~1;
    for (int x = x0; x < x1; x += w)
        for (int i = 0; i < n; i++) {
            const box_t *b = &r[i];
            const int a = b->x0 > x ? b->x0 : x, e = b->x1 < x + w ? b->x1 : x + w;
            if (a >= e) continue;
            for (int y = b->y0; y < b->y1; y += h) send_tile(a, y, e, y + h < b->y1 ? y + h : b->y1);
        }
}

// ----- what changed: this frame's list against the last one's -----

#define NDMG 8
static box_t dmg[NDMG + 1];
static int ndmg;
#define SPLIT_PX 2500                  // two rectangles become one when that sends no more than this over the two

static long area(const box_t *b) { return (long)(b->x1 - b->x0) * (b->y1 - b->y0); }
static box_t join(const box_t *a, const box_t *b)
{
    return (box_t){ a->x0 < b->x0 ? a->x0 : b->x0, a->y0 < b->y0 ? a->y0 : b->y0, a->x1 > b->x1 ? a->x1 : b->x1, a->y1 > b->y1 ? a->y1 : b->y1 };
}
static void damage(box_t b)
{
    if (b.x0 >= b.x1 || b.y0 >= b.y1) return;
    for (bool again = true; again;) {                  // into any rectangle it all but shares its pixels with
        again = false;
        for (int i = 0; i < ndmg; i++) {
            box_t u = join(&dmg[i], &b);
            if (area(&u) > area(&dmg[i]) + area(&b) + SPLIT_PX) continue;
            b = u; dmg[i] = dmg[--ndmg]; again = true;
            break;
        }
    }
    dmg[ndmg++] = b;
    if (ndmg <= NDMG) return;
    int bi = 0, bj = 1; long best = -1;                // one too many: the pair whose union adds the least
    for (int i = 0; i < ndmg; i++) for (int j = i + 1; j < ndmg; j++) {
        box_t u = join(&dmg[i], &dmg[j]);
        long add = area(&u) - area(&dmg[i]) - area(&dmg[j]);
        if (best < 0 || add < best) { best = add; bi = i; bj = j; }
    }
    box_t u = join(&dmg[bi], &dmg[bj]);
    dmg[bj] = dmg[--ndmg]; dmg[bi] = dmg[--ndmg];
    damage(u);
}

static void changed(uint32_t hash, int x0, int y0, int x1, int y1)
{
    // a screen's moving part (.draw_moving) changes nothing outside its boxes, this frame's and the last one's, while the
    // rest stands still: that's what the screen says of it, and it saves drawing a whole dial for the edge that moved
    if (boxed && (hash & 1)) {
        for (int k = 0; k < nmb + nmb_last; k++) {
            const int *m = k < nmb ? mb_now[k] : mb_last[k - nmb];
            damage((box_t){ x0 > m[0] ? x0 : m[0], y0 > m[1] ? y0 : m[1], x1 < m[2] ? x1 : m[2], y1 < m[3] ? y1 : m[3] });
        }
        return;
    }
    damage((box_t){ x0, y0, x1, y1 });
}

static inline bool same(const op_t *o, const last_t *p) { return o->hash == p->hash && !memcmp(&o->x0, &p->x0, 8); }

#define LOOK 16
static void diff(void)
{
    int i = 0, j = 0, n = nops, m = nlast;
    while (i < n && j < m && same(op_at(i), &last[j])) { i++; j++; }
    while (n > i && m > j && same(op_at(n - 1), &last[m - 1])) { n--; m--; }
    while (i < n || j < m) {
        int a = n - i, b = m - j;                       // how many to skip on each side (all, when nothing matches again)
        for (int d = 1, max = a + b < LOOK ? a + b : LOOK; d <= max; d++) {
            bool hit = false;
            for (int k = 0; k <= d && !hit; k++) if (i + k < n && j + d - k < m && same(op_at(i + k), &last[j + d - k])) { a = k; b = d - k; hit = true; }
            if (hit) break;
        }
        if (a == n - i && b == m - j && a && b) a = b = 1;   // nothing in sight: one of each, and look again from there
        for (; a; a--, i++) { const op_t *o = op_at(i); changed(o->hash, o->x0, o->y0, o->x1, o->y1); }
        for (; b; b--, j++) changed(last[j].hash, last[j].x0, last[j].y0, last[j].x1, last[j].y1);
        while (i < n && j < m && same(op_at(i), &last[j])) { i++; j++; }
    }
}

// ----- a frame -----

static void clip_reset(void)
{
    fc_on = false;
    shape_clip_reset(); cov_y0 = 0; cov_y1 = FIG_H;
    cov_ry0 = 0; cov_ry1 = FIG_REF_H;
}
static void pass_begin(void)
{
    used = 0; nops = 0; nclips = 1; pend = NULL; overflow = any_solid = moving = false;
    frame_hash = still_hash = 2166136261u;
    clip_reset();
}

void gfx_init(void)
{
    arena = heap_caps_malloc(DL_ARENA, MALLOC_CAP_8BIT);
    at_ = heap_caps_malloc(DL_OPS * sizeof *at_, MALLOC_CAP_8BIT);
    last = heap_caps_malloc(DL_OPS * sizeof *last, MALLOC_CAP_8BIT);
    clips = heap_caps_calloc(DL_CLIPS, sizeof *clips, MALLOC_CAP_8BIT);
    clip_h = heap_caps_calloc(DL_CLIPS, sizeof *clip_h, MALLOC_CAP_8BIT);
    for (int i = 0; i < 2; i++) band[i] = heap_caps_malloc(BAND_BYTES, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    if (!arena || !at_ || !last || !clips || !clip_h || !band[0] || !band[1]) { ESP_LOGE(TAG, "no memory for the frame's list"); abort(); }
    clips[0] = (dl_clip_t){ 0, 0, FIG_W, FIG_H, 0, 0, NULL, NULL, false };
    nclips = 1;
#ifndef HOST
    fig_console_add("gfxprof", cmd_prof);
#endif
}

void gfx_invalidate(void) { all = true; }

void gfx_moving_boxes(int b[][4], int n, const void *who)
{
    memcpy(mb_last, mb_now, sizeof mb_last); nmb_last = nmb; mb_who_last = mb_who;
    mb_who = who;
    nmb = n > FIG_MOVING_MAX ? FIG_MOVING_MAX : n;
    for (int i = 0; i < nmb; i++) {
        mb_now[i][0] = (int)floorf(gfx_px(b[i][0])) - 2; mb_now[i][1] = (int)floorf(gfx_px(b[i][1])) - 2;
        mb_now[i][2] = (int)ceilf(gfx_px(b[i][2])) + 2; mb_now[i][3] = (int)ceilf(gfx_px(b[i][3])) + 2;
    }
}
void gfx_moving(bool on) { moving = on; }

void gfx_begin(void)
{
    t_begin = esp_timer_get_time();
    { extern void text__frame(void); text__frame(); }
    windowed = false; win0 = 0; win1 = FIG_H;
    pass_begin();
}

/// After the frame's drawing: true when it must be drawn again (the list didn't fit, so the frame goes out window by
/// window, each recorded on its own). Then gfx_end.
bool gfx_again(void)
{
    finish();
    if (!windowed) {
        if (!overflow) return false;
        if (over_valid && !all && !gfx_skip_off && over_hash == frame_hash) return false;     // on the panel already
        over_hash = frame_hash; st.over++;
        windowed = true; win0 = 0; win1 = FIG_H / 3 & ~1;
        pass_begin();
        return true;
    }
    if (overflow && win1 - win0 > 16) { win1 = win0 + (((win1 - win0) / 2) & ~1); pass_begin(); return true; }
    if (overflow) ESP_LOGE(TAG, "rows %d to %d don't fit the list: drawn in part", win0, win1);
    send_boxes(&(box_t){ 0, win0, FIG_W, win1 }, 1);
    if (win1 >= FIG_H) return false;
    int h = win1 - win0;
    win0 = win1; win1 = win0 + ((h * 3 / 2) & ~1);
    if (win1 > FIG_H) win1 = FIG_H;
    pass_begin();
    return true;
}

static bool sent;
bool gfx_sent(void) { return sent; }

void gfx_end(void)
{
    finish();
    int64_t t1 = esp_timer_get_time();
    st.rec += t1 - t_begin; if (t1 - t_begin > st.rec_max) st.rec_max = t1 - t_begin;
    if (nops > st.ops_max) st.ops_max = nops;
    if (used > st.bytes_max) st.bytes_max = used;
    ndmg = 0;
    if (windowed) { sent = true; over_valid = true; all = false; nlast = 0; windowed = false; }
    else if (overflow) sent = false;                                         // (the same as the last one)
    else {
        if (all || gfx_skip_off || over_valid) { ndmg = 1; dmg[0] = (box_t){ 0, 0, FIG_W, FIG_H }; }
        else { boxed = nmb && nmb_last && mb_who == mb_who_last && still_hash == still_last; diff(); }
        still_last = still_hash;
        over_valid = false; all = false;
        int64_t t2 = esp_timer_get_time();
        st.diff += t2 - t1;
        send_boxes(dmg, ndmg);
        nlast = nops;
        for (int i = 0; i < nops; i++) { const op_t *o = op_at(i); last[i] = (last_t){ o->hash, o->x0, o->y0, o->x1, o->y1 }; }
        sent = ndmg > 0;
    }
    int64_t t3 = esp_timer_get_time();
    gfx_send_occ_us = t3 - t1;
    if (sent) { gfx_sends++; st.sends++; gfx_send_us += t3 - t1; }
    if (t3 - t1 > st.out_max) st.out_max = t3 - t1;
    if (sent) {
        prof_f.n++; prof_f.rec += t1 - t_begin; prof_f.out += t3 - t1;
        if (t3 - t_begin > prof_f.worst) prof_f.worst = t3 - t_begin;
        if (t3 - t_begin > 50000) prof_f.slow++;
    }
    st.frames++;
    if (sent && gfx_mark_t0) {
        ESP_LOGI(TAG, "touch to photon: sampled +0, recorded +%.1f, sent +%.1f ms", (t1 - gfx_mark_t0) / 1000.0, (t3 - gfx_mark_t0) / 1000.0);
        gfx_mark_t0 = 0;
    }
    { extern volatile int64_t text_raster_us; extern volatile int text_raster_n;
      extern char *nav_prof;
      if (t3 - t_begin > 120000 && !gfx_stats_quiet_slow)
          ESP_LOGW(TAG, "slow frame: %.1f ms recording (%d glyphs rasterised in %.1f), %.1f ms drawing and sending %d boxes; %s", (t1 - t_begin) / 1000.0,
                   text_raster_n, text_raster_us / 1000.0, (t3 - t1) / 1000.0, ndmg, nav_prof ? nav_prof : "");
      text_raster_us = 0; text_raster_n = 0; }
}

// ----- the calls that mean something only with a frame buffer -----

uint8_t *gfx_rgb(void) { return NULL; }
void gfx_touch(int x0, int y0, int x1, int y1) { }
void gfx_probe_begin(void) { }
bool gfx_probe_end(void) { return false; }
bool gfx_probing(void) { return false; }
bool gfx_probe_worth(void) { return false; }
uint32_t gfx_probe_hash(bool *dirty) { if (dirty) *dirty = true; return 0; }
void gfx_skip(void) { gfx_skipped++; }
void gfx_hash_f(int tag, const float *v, int n) { }
void gfx_hash_bytes(const void *p, size_t n) { }
void gfx_hash_dirty(void) { }
void gfx_hash_hold(bool on) { }
void gfx_retain(void) { }
void gfx_frame_region(void) { }
bool gfx_retain_ok(void) { return false; }
bool gfx_snap_begin(void) { return false; }              // (drawn as it is, under what covers it)
void gfx_snap_end(void) { }
void gfx_snap_blit(float k, float tx, float ty, float a, float dcx, float dcy, float dr) { }
bool gfx_wait_idle(int ms) { board_lcd_sync(); return true; }

// ----- clips -----

void gfx__frame_clip_set_px(int x0, int y0, int x1, int y1)
{
    fc = (box_t){ x0 < 0 ? 0 : x0, y0 < 0 ? 0 : y0, x1 > FIG_W ? FIG_W : x1, y1 > FIG_H ? FIG_H : y1 };
    if (fc.x1 < fc.x0) fc.x1 = fc.x0;
    if (fc.y1 < fc.y0) fc.y1 = fc.y0;
    fc_on = true;
}
void gfx_frame_clip(int x0, int y0, int x1, int y1)
{
    fc_req = (box_t){ x0 < 0 ? 0 : x0, y0 < 0 ? 0 : y0, x1 > FIG_REF_W ? FIG_REF_W : x1, y1 > FIG_REF_H ? FIG_REF_H : y1 };
    gfx__frame_clip_set_px((int)floorf(gfx_px(x0)) & ~1, (int)floorf(gfx_px(y0)) & ~1, ((int)ceilf(gfx_px(x1)) + 1) & ~1, ((int)ceilf(gfx_px(y1)) + 1) & ~1);
}
void gfx_frame_clip_off(void) { fc_on = false; }
void gfx_frame_clip_end_clean(void) { fc_on = false; }
bool gfx__frame_clip_px(int *x0, int *y0, int *x1, int *y1)
{
    if (!fc_on) return false;
    *x0 = fc.x0; *y0 = fc.y0; *x1 = fc.x1; *y1 = fc.y1;
    return true;
}
bool gfx_frame_clip_get(int *x0, int *y0, int *x1, int *y1)
{
    if (!fc_on) return false;
    *x0 = fc_req.x0; *y0 = fc_req.y0; *x1 = fc_req.x1; *y1 = fc_req.y1;
    return true;
}
void gfx_cov_clip(int y0, int y1)
{
    cov_ry0 = y0 < 0 ? 0 : y0; cov_ry1 = y1 > FIG_REF_H ? FIG_REF_H : y1;
    gfx__cov_clip_set_px((int)floorf(gfx_px(y0)), (int)ceilf(gfx_px(y1)));
}
void gfx_cov_clip_get(int *y0, int *y1) { *y0 = cov_ry0; *y1 = cov_ry1; }
void gfx__cov_clip_px(int *y0, int *y1) { *y0 = cov_y0; *y1 = cov_y1; }
void gfx__cov_clip_set_px(int y0, int y1) { cov_y0 = y0 < 0 ? 0 : y0; cov_y1 = y1 > FIG_H ? FIG_H : y1; }

// ----- pixels and rows -----

typedef struct { int16_t x, y; uint8_t r, g, b, a; uint32_t over; } px_t;
static void x_px(const void *v)
{
    const px_t *p = v;
    if (p->x < dl_tgt.x0 || p->x >= dl_tgt.x1 || p->y < dl_tgt.y0 || p->y >= dl_tgt.y1) return;
    uint8_t *d = dl_at(p->x, p->y);
    if (p->over) shape_over_px(d, p->r, p->g, p->b, p->a); else shape_blend_px(d, p->r, p->g, p->b, p->a);
}
static void px(int x, int y, float r, float g, float b, float a, int over)
{
    if ((unsigned)x >= FIG_W || (unsigned)y >= FIG_H || !(a > 0)) return;
    px_t *o = dl_add(x_px, sizeof *o, DL_FRAME, x, y, x + 1, y + 1);
    if (o) { o->x = (int16_t)x; o->y = (int16_t)y; o->r = shape_u8(r); o->g = shape_u8(g); o->b = shape_u8(b); o->a = shape_u8(a); o->over = over; }
}
void gfx_over(int x, int y, float r, float g, float b, float a) { px(x, y, r, g, b, a, 1); }
void gfx_blend(int x, int y, fig_color_t c, float a) { px(x, y, c.r, c.g, c.b, a, 0); }

void gfx__cov_px(uint8_t *p, const uint8_t *cov, int n, uint32_t rgb, int alpha)
{
    const int cr = (rgb >> 16) & 255, cg = (rgb >> 8) & 255, cb = rgb & 255;
    for (int i = 0; i < n; i++, p += 3) {
        int v = cov[i];
        if (!v) continue;
        int k = ((v + (v >> 7)) * alpha) >> 8;
        if (k >= 256) { p[0] = (uint8_t)cr; p[1] = (uint8_t)cg; p[2] = (uint8_t)cb; continue; }
        int ik = 256 - k;
        p[0] = (uint8_t)((p[0] * ik + cr * k + 128) >> 8);
        p[1] = (uint8_t)((p[1] * ik + cg * k + 128) >> 8);
        p[2] = (uint8_t)((p[2] * ik + cb * k + 128) >> 8);
    }
}

// rows y0…y0 + n − 1 of [x0, x1), each multiplied by its own k / 256: a fade is one operation, not one a row
typedef struct { int16_t y0, n, x0, x1; uint16_t k[]; } scale_t;
static void x_scale(const void *v)
{
    const scale_t *o = v;
    int x0 = o->x0 > dl_tgt.x0 ? o->x0 : dl_tgt.x0, x1 = o->x1 < dl_tgt.x1 ? o->x1 : dl_tgt.x1;
    if (x0 >= x1) return;
    for (int y = o->y0 > dl_tgt.y0 ? o->y0 : dl_tgt.y0; y < o->y0 + o->n && y < dl_tgt.y1; y++) {
        int k = o->k[y - o->y0], n = (x1 - x0) * 3;
        uint8_t *p = dl_at(x0, y);
        if (k >= 256) continue;
        if (k <= 0) { memset(p, 0, n); continue; }
        while (n && ((uintptr_t)p & 3)) { *p = (uint8_t)((*p * k + 128) >> 8); p++; n--; }
        uint32_t *w = (uint32_t *)(void *)p;
        for (; n >= 4; n -= 4, w++) {
            uint32_t q = *w;
            if (!q) continue;
            uint32_t lo = ((q & 0x00FF00FF) * k + 0x00800080) >> 8 & 0x00FF00FF, hi = (((q >> 8) & 0x00FF00FF) * k + 0x00800080) & 0xFF00FF00;
            *w = lo | hi;
        }
        p = (uint8_t *)w;
        for (; n; n--, p++) *p = (uint8_t)((*p * k + 128) >> 8);
    }
}
static scale_t *scale_op;              // the last operation, when it's a fade that the next row may join
void gfx_scale_row(int y, int x0, int x1, int k)
{
    if ((unsigned)y >= FIG_H || k >= 256) return;
    if (x0 < 0) x0 = 0;
    if (x1 > FIG_W) x1 = FIG_W;
    if (x0 >= x1) return;
    if (k < 0) k = 0;
    op_t *o = pend;
    if (o && o->fn == x_scale && scale_op && scale_op->x0 == x0 && scale_op->x1 == x1 && scale_op->y0 + scale_op->n == y && !o->clip &&
        !windowed && (uint8_t *)o + o->len == arena + used && used + ALIGN <= DL_ARENA - DL_SCRATCH && !fc_on) {
        size_t have = (o->len - sizeof *o - sizeof(scale_t)) / 2;
        if ((size_t)scale_op->n >= have) { memset(arena + used, 0, ALIGN); used += ALIGN; o->len = (uint16_t)(o->len + ALIGN); }
        scale_op->k[scale_op->n++] = (uint16_t)k;
        o->y1 = (int16_t)(y + 1);
        return;
    }
    scale_t *s = dl_add(x_scale, sizeof *s + 2, DL_FRAME, x0, y, x1, y + 1);
    scale_op = s;
    if (!s) return;
    s->y0 = (int16_t)y; s->n = 1; s->x0 = (int16_t)x0; s->x1 = (int16_t)x1; s->k[0] = (uint16_t)k;
}
void gfx_scale_rect(int x0, int y0, int x1, int y1, int k)
{
    if (y0 < 0) y0 = 0;
    if (y1 > FIG_H) y1 = FIG_H;
    for (int y = y0; y < y1; y++) gfx_scale_row(y, x0, x1, k);
}

// ----- the frame log -----

void gfx_log_stats_quiet(void) { memset(&st, 0, sizeof st); }
void gfx_log_stats(void) { if (!gfx_stats_hold) gfx_log_stats_now(); }
void gfx_log_stats_now(void)
{
    typeof(st) s = st;
    memset(&st, 0, sizeof st);
    if (!s.frames) return;
    ESP_LOGI(TAG, "%d frames: recording %.2f ms (max %.1f), comparing %.2f; the most: %d operations, %u bytes%s", s.frames, s.rec / 1000.0 / s.frames,
             s.rec_max / 1000.0, s.diff / 1000.0 / s.frames, s.ops_max, (unsigned)s.bytes_max, s.over ? "; some in windows" : "");
    if (s.sends) ESP_LOGI(TAG, "%d sent, each: drawing %.2f ms, waiting for the panel %.2f, %.1fk px in %.1f boxes, %d bands; the longest %.1f ms", s.sends,
                          s.raster / 1000.0 / s.sends, s.wait / 1000.0 / s.sends, s.sent_px / 1000.0 / s.sends, (float)s.rects / s.sends, s.bands / s.sends, s.out_max / 1000.0);
}

// ----- the frame over the console: the list drawn again, a few rows at a time, in the panel's 16-bit form (shot_codec.h) -----

volatile bool gfx_want_snap, gfx_want_panel;
#define SHOT_LINES 8
static const uint8_t bayer[4][4] = { { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 } };
void gfx__conv_row(const uint8_t *src, uint16_t *out, int w, int x, int y)      // as gfx.c's: the same dither
{
    for (int i = 0; i < w; i++, src += 3) {
        int d = bayer[y & 3][(x + i) & 3], v;
        v = src[0] + (d >> 1) - 4; int r = v < 0 ? 0 : v > 255 ? 255 : v;
        v = src[1] + 2 + (d >> 2) - 4; int g = v < 0 ? 0 : v > 255 ? 255 : v;
        v = src[2] + (d >> 1) - 4; int b = v < 0 ? 0 : v > 255 ? 255 : v;
        uint16_t p = (uint16_t)((r >> 3) << 11 | (g >> 2) << 5 | b >> 3);
        out[i] = (uint16_t)(p >> 8 | p << 8);
    }
}
static bool say(const char *b, size_t n) { bool ok = fwrite(b, 1, n, stdout) == n; fflush(stdout); return ok; }
#define ZRAW SHOT_ROW_MAX(FIG_W)
#define ZB64 (ZRAW * 4 / 3 + 48)
void gfx_dump_rows(int y0, int y1)
{
    if (y0 < 0) y0 = 0;
    if (y1 > FIG_H) y1 = FIG_H;
    uint8_t *rgb = heap_caps_malloc(FIG_W * SHOT_LINES * 3, MALLOC_CAP_8BIT);
    uint16_t *img = heap_caps_malloc(FIG_W * (SHOT_LINES + 4) * 2, MALLOC_CAP_8BIT);       // the four rows above, then the band
    uint8_t *zb = heap_caps_malloc(ZRAW + ZB64, MALLOC_CAP_8BIT);
    if (rgb && img && zb && !windowed && !over_valid) {
        char *out = (char *)zb + ZRAW;
        fflush(stdout);
        for (int y = y0 >= 4 ? y0 - 4 : y0, lead = y0 - y; y < y1;) {                       // (lead: rows drawn only to be looked back at)
            int n = lead ? lead : y1 - y < SHOT_LINES ? y1 - y : SHOT_LINES;
            draw_band(rgb, 0, y, FIG_W, y + n);
            for (int j = 0; j < n; j++) gfx__conv_row(rgb + j * FIG_W * 3, img + (4 + j) * FIG_W, FIG_W, 0, y + j);
            const uint16_t *base = img - (ptrdiff_t)(y - 4) * FIG_W;
            for (int j = 0; j < n && !lead; j++) {
                int k = shot_encode_row(base, FIG_W, y + j, 0, FIG_W, 0, y + j >= 4 ? FIG_W : 0, zb);
                int h = snprintf(out, ZB64, "@Z %d %d %d %08lx ", y + j, 0, FIG_W, (unsigned long)esp_rom_crc32_le(0, zb, k));
                size_t m = 0;
                mbedtls_base64_encode((unsigned char *)out + h, ZB64 - h - 2, &m, zb, k);
                out[h + m] = '\n';
                if (!say(out, h + m + 1)) { y = y1; break; }
            }
            memmove(img, img + n * FIG_W, 4 * FIG_W * 2);
            y += n; lead = 0;
            esp_task_wdt_reset();
        }
        say("@END\n", 5);
    } else say("@ERR shot: no memory\n", 21);
    heap_caps_free(rgb); heap_caps_free(img); heap_caps_free(zb);
}
void gfx_dump(void)
{
    bool panel = gfx_want_panel;
    if (!panel && !gfx_want_snap) return;
    gfx_want_panel = gfx_want_snap = false;
    char head[64];
    int n = snprintf(head, sizeof head, "\n@FB %d %d z %s %lld\n", FIG_W, FIG_H, panel ? "panel" : "fb", (long long)esp_timer_get_time());
    fflush(stdout);
    if (say(head, n)) gfx_dump_rows(0, FIG_H);
}
#ifdef HOST
uint16_t *gfx__shadow(void) { return NULL; }
int gfx__burst_count(void) { return 0; }
#endif

#endif
