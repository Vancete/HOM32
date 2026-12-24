// A recording kept in flash while it is made (the "rec" partition), for a chip whose whole RAM is smaller than one: 30 s
// of 16 kHz mono is 960 KB. It is read back in place through the cache, so audio_rec_stop hands out a plain pointer as it
// does from PSRAM. The partition's two halves take turns: the last recording stays valid until the next one starts.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/// How many samples a recording can hold (0: no such partition, recordings come back empty).
size_t voice_flash_open(void);
/// A new recording, in the half the last one didn't use.
void voice_flash_begin(void);
/// Samples at its end; false when it's full. Up to 2 ms, and a sector's erase (~45 ms) where nobody had time to clean it.
bool voice_flash_add(const int16_t *s, size_t n);
/// The recording, in place.
const int16_t *voice_flash_end(size_t *n);
/// The frame loop, with nothing moving: one sector of the free half cleaned for the next recording, if one needs it.
void voice_flash_idle(void);
