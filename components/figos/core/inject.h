// Input played from the console (the developer kit: bin/hom32 dev --target board …), for a board driver that has a touch
// panel and the two buttons: the simulator's words (tools/host). Panel pixels, seconds; real input is untouched.
//   in tap X Y [S]             a finger for S (0.1)          in hold X Y [S]     the same, 1 s by default
//   in drag X0 Y0 X1 Y1 S      a finger moving, resting 50 ms at the end, then lifted
//   in swipe up|down|left|right|back                        across the middle in 0.25 s (back: from the left edge)
//   in down X Y, in move X Y, in up                         a finger by hand
//   in button top|bottom|side down|up|press|hold|double     press 80 ms; hold 800 ms; double: two presses 120 ms apart
#pragma once
#include <stdbool.h>

enum { INJ_TOP, INJ_BOTTOM, INJ_SIDE, INJ_BUTTONS };

/// The console's words: `in`, `tap`, `drag`.
void inject_register(void);
/// A finger being played now: 1 with its place, 0 it has just been lifted (this read has no finger), -1 nothing played.
int inject_touch(int *x, int *y);
bool inject_button(int b);
/// Anything being played (the frame loop polls while the screen is off).
bool inject_active(void);
