// IMA ADPCM in a WAV file (format 0x11, 16 kHz mono, 256-byte blocks of 505 samples): a voice note at 8 KB a second,
// which ffmpeg, AVFoundation and every WAV reader with IMA support decode.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/// Bytes the WAV of n samples takes.
size_t adpcm_wav_size(size_t n);
/// The WAV of n samples at rate, in pieces: adpcm_next writes its next k bytes (adpcm_wav_size(n) in all). pcm stays the
/// caller's.
typedef struct { const int16_t *pcm; size_t n, at; int rate, idx; uint8_t b[256]; int have, used; bool begun; } adpcm_t;
void adpcm_begin(adpcm_t *e, const int16_t *pcm, size_t n, int rate);
void adpcm_next(adpcm_t *e, uint8_t *out, size_t k);
/// All of it into out (adpcm_wav_size(n) bytes). Returns its length.
size_t adpcm_wav(const int16_t *pcm, size_t n, int rate, uint8_t *out);
