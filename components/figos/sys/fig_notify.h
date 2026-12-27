// (the OS's side of notifications: figos.h has fig_notify for apps)
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <time.h>

struct fig_app;

void fig_notify_step(float dt);
void fig_notify_draw(void);

// One that has to be looked at: kept in the list with no sound (it may come at night), and a yellow edge swells round the
// glass until it has been: once over whatever shows, then on the clock, every few seconds.
/// Its id, 0 if there was no room. card: it slides down too (false: a dialog of its own says it now).
uint32_t fig__note_important(const struct fig_app *app, const char *title, const char *text, void (*on_tap)(void *data), const void *data, int n, bool card);
/// It was looked at (its dialog was answered) / it is no longer so: out of the list.
void fig__note_looked_at(uint32_t id);
void fig__note_over(uint32_t id);
/// How thick the edge is now, px (0: there is none), and drawn over everything.
float fig__edge_now(void);
void fig__edge_draw(void);
/// The touch: true when the card took it.
bool fig_notify_touch(bool on, float x, float y);
bool fig_notify_showing(void);
/// A finger on the card is forgotten (the screen locked): no tap fires.
void fig_notify_touch_cancel(void);

// ----- the kept notifications (the list left of the watch face) -----
#define FIG_NOTES_MAX 20
typedef struct {
    const struct fig_app *app;
    char title[48], text[120];
    uint32_t id;                     // unique for the run
    double t;                        // fig_now() when it came
    time_t wall;                     // the wall clock then (≤ 1700000000: not set)
} fig_note_t;
int fig_notes_count(void);
/// Newest first.
const fig_note_t *fig_note_at(int i);
/// Its index now, −1 when it's gone.
int fig_note_find(uint32_t id);
/// Changes whenever the list does.
uint32_t fig_notes_version(void);
/// Notifications that came since the list was last seen (the face's dot).
int fig_notes_unread(void);
void fig_notes_seen(void);
/// Opened (its app's tap, then it's removed) / dismissed / all cleared.
void fig_note_open(int i);
void fig_note_dismiss(int i);
void fig_notes_clear(void);
/// When it came: "10:07" with the wall clock set, else "now", "5 min", "2 h".
void fig_note_when(const fig_note_t *n, char *out, int len);
