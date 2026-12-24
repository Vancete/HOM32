// (the OS's own side of fig_audio.h)
#pragma once
#include "fig_audio.h"

#define AUDIO_RATE 16000

void audio_init(void);
void audio_volume(int pct);
/// Playing: samples go out as they're given (blocking while the codec takes them); audio_level follows them.
void audio_play(const int16_t *s, size_t n);
void audio_play_end(void);
/// The live level, 0…1, of what plays; −1 when nothing does.
float audio_level(void);
/// Something plays now (a reply, the chime).
bool audio_speaking(void);
/// A short chime from the speaker.
void audio_tone(void);
