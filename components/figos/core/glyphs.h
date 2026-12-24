// GFX_BANDS: glyphs (and the toolkit's icons) kept rasterised in flash, and the operations that draw them (dl.h).
// Without PSRAM there's no room for a glyph cache or for text layers' bitmaps; and rasterising an outline costs the
// ESP32-C6 (no FPU) milliseconds. So each glyph is rasterised once, the first time it's drawn, and appended to a flash
// partition that stays mapped: from then on, across restarts too, drawing it reads flash (design/os/esp32-c6.md).
#pragma once
#include "dl.h"

#if GFX_BANDS

/// A kept glyph: 4 bytes a unit from the store's start; 0: nothing to draw (a space).
typedef uint32_t gref_t;
#define GREF_NONE 0xFFFFFFFFu          // not kept

typedef struct {
    uint32_t key;                      // the key's hash: a slot torn by a power cut doesn't match it
    uint16_t len;                      // bytes, this header included
    int16_t w, h, ox, oy;              // the bitmap, and where its top left is from the glyph's origin
    uint16_t at[];                     // where row 0, 8, 16 … starts, from the first row's byte; then the rows (rle)
} ghdr_t;

#define GKEY(font, q, phase, gi) ((uint64_t)(font) << 30 | (uint64_t)(q) << 18 | (uint64_t)(phase) << 16 | (uint32_t)(gi))   // 38 bits
#define GLYPH_PHASE 2                  // letters are kept at every half pixel (in quarters), across: more would double the store
#define GKEY_ICON 200                  // the toolkit's icons, as a font: gi the icon, q its size
#define GLYPH_MAX_W 254                // px: wider ones aren't kept

/// The store, opened (or started again, when its fonts aren't these): fonts_id says which. False: no partition.
bool glyphs_open(uint32_t fonts_id);
gref_t glyphs_find(uint64_t key);
/// Keeps a glyph, its rows given from the top a few at a time (w bytes each), so a big one needs no bitmap of its own:
/// glyphs_new (false: no room, no store), glyphs_rows until h have come, glyphs_done. GREF_NONE: it wasn't kept
/// (glyphs_frame starts a full store again). w or h 0: nothing to draw.
bool glyphs_new(uint64_t key, int w, int h, int ox, int oy);
void glyphs_rows(const uint8_t *px, int n);
gref_t glyphs_done(void);
const ghdr_t *glyphs_at(gref_t r);     // NULL for 0
/// Before a frame's recording: true when the store was full and has been started again (every gref_t is void).
bool glyphs_frame(void);
void glyphs_stats(int *count, int *bytes, int *added);

typedef struct { gref_t g; int16_t x, y; } gpos_t;       // a glyph's origin

/// Glyphs moved by (dx, dy), as gfx_cov_row blends: alpha 0…256. The box is all of them (NULL: worked out here).
void glyphs_draw(const gpos_t *g, int n, int dx, int dy, uint32_t rgb, int alpha, const int16_t box[4]);
/// The same scaled by k about (x, y).
void glyphs_draw_scaled(const gpos_t *g, int n, float x, float y, float k, uint32_t rgb, int alpha, const int16_t box[4]);

typedef struct { gref_t g; float x, y, c, s; } gturn_t;  // a glyph's origin, and its baseline's direction (cos, sin; y down)
/// Glyphs turned, each scaled by k about its origin (curved text).
void glyphs_draw_turned(const gturn_t *g, int n, float k, uint32_t rgb, int alpha);

#endif
