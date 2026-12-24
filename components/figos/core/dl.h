// GFX_BANDS: a frame without a frame buffer (design/os/esp32-c6.md). For boards with no PSRAM, where 480 × 480 × 3 bytes
// fit nowhere: drawing calls are recorded as a list of operations; at gfx_end the list is compared with the last frame's,
// and only the rectangles where they differ are drawn, a band at a time, by running the recorded operations again into a
// band buffer that goes to the panel by DMA while the next one is filled.
//
// An operation is a function and its arguments (copied into the list), with a box in panel pixels that holds everything it
// draws. The function writes through dl_tgt, inside its clip. Everything the arguments point at must stay as it is until
// gfx_end returns (flash, the glyph store, a layer of this frame); what a pointer's bytes hold isn't seen by the
// comparison, so a caller that points at memory that changes adds a hash of it with dl_salt.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "gfx.h"

#if GFX_BANDS

typedef void (*dl_fn)(const void *args);

/// A clip in panel pixels, as it stood when an operation was recorded.
typedef struct {
    int16_t x0, y0, x1, y1;            // [x0, x1) × [y0, y1)
    int16_t ry0, ry1;
    const int16_t *rx0, *rx1;          // each row's own [x0, x1), rows ry0…ry1 (NULL: off; shape_clip_rows)
    bool round;                        // inside the round glass
} dl_clip_t;

enum { DL_SHAPE, DL_TEXT, DL_FRAME };  // which clip an operation obeys: the shapes', the text's rows, the frame's alone

/// Records an operation: room for its arguments (zeroed; fill them without padding holes: they are hashed as bytes), or
/// NULL when nothing of its box is inside the clip. The room is good until the next dl_add.
void *dl_add(dl_fn fn, size_t size, int clip, int x0, int y0, int x1, int y1);
/// The operation just added covers opaquely what shape__covers says (what's under it needn't be drawn).
void dl_solid(void);
/// Adds to the hash of the operation just added (what its pointers hold).
void dl_salt(uint32_t h);
uint32_t dl_hash(uint32_t h, const void *p, size_t n);

/// Where a running operation draws: pixel (x, y) is at dl_at(x, y), RGB888, inside [x0, x1) × [y0, y1).
typedef struct {
    uint8_t *fb;                       // biased: the byte of pixel (0, 0), were it there
    int stride;                        // bytes a row
    int x0, y0, x1, y1;
    const dl_clip_t *clip;             // round and rows
} dl_tgt_t;
extern dl_tgt_t dl_tgt;
static inline uint8_t *dl_at(int x, int y) { return dl_tgt.fb + y * dl_tgt.stride + x * 3; }

// shapes.c's side
void shape__clip_now(dl_clip_t *c);                                               // the shapes' clip while recording
bool shape__covers(dl_fn fn, const void *args, int x0, int y0, int x1, int y1);   // a solid operation covers this box whole

/// The last frame's list drawn again into out ((x1 − x0) × (y1 − y0) × 3), for the host's checks. False: it wasn't kept (it
/// went out in windows).
bool gfx__raster(uint8_t *out, int x0, int y0, int x1, int y1);

#endif
