// (the OS's own side of fig_face.h)
#pragma once
#include "fig_face.h"

/// The progress of the app's ongoing activity (0…1, −1 indeterminate or none): the device list's ring.
float fig_ongoing_progress(const struct fig_app *app, bool *has);
// ----- the OS's (home.c, os.c) -----
/// The face drawn through f at alpha a (the home pager's page).
void fig__face_draw(const fig_xf_t *f, float a);
void fig__face_step(float dt, bool visible);
/// A tap on the face (screen px); true when something took it.
bool fig__face_tap(float x, float y);
void fig__face_press(float x, float y, bool down);
/// Tall is the face: Settings has a row for what it shows (sys/tall.h).
bool fig__face_is_tall(void);
/// The screen woke: the wake motion.
void fig__face_wake(void);
/// The slots' choices read again from the settings.
void fig__face_reload(void);
/// A product's default provider for a slot ("md", "b": a face's code and a slot's id), tried before the OS's
/// defaults; NULL: none. The OS's definition is weak and returns NULL: a product defines its own to replace it.
const char *fig__face_product_default(const char *face, const char *slot);
