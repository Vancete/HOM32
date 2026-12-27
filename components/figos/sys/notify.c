// Notifications: a card that slides down from the top over whatever shows (spring 350/0.75), with a sound, for 4 s; a
// tap opens it (the app's on_tap), a swipe up puts it away. One at a time; a new one replaces the one showing.
// Every notification is also kept, newest first, for the notifications list left of the watch face (home.c): the last
// FIG_NOTES_MAX; opening one (from the card or the list) removes it, as Wear's auto-cancel does.
// One that has to be looked at (fig__note_important) also has the glass's edge: a yellow border that swells and goes again.
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "fig_os.h"
#include "fig_clock.h"
#include "esp_heap_caps.h"
#include "fig_notify.h"
#include "figos.h"
#include "fig_home.h"
#include "fig_list_detail.h"
#include "widgets.h"
#include "../hub/hub.h"

#define C 233.0f

// ----- the kept notifications -----

typedef struct {
    fig_note_t n;
    void (*tap)(void *);
    void *ctx;
    bool hasData, waits;             // waits: important, and not looked at yet
    uint8_t data[32];
} rec_t;

static rec_t *recs;                  // FIG_NOTES_MAX, PSRAM; recs[0] the newest
static int nrecs, unread;
static uint32_t nextId = 1, version;

static void keep(const fig_app_t *app, const char *title, const char *text, void (*tap)(void *), void *ctx, const void *data, int n)
{
    if (!recs) recs = heap_caps_calloc(FIG_NOTES_MAX, sizeof(rec_t), MALLOC_CAP_SPIRAM);
    if (!recs) return;
    if (nrecs == FIG_NOTES_MAX) nrecs--;                       // the oldest goes
    memmove(&recs[1], &recs[0], nrecs * sizeof(rec_t));
    rec_t *r = &recs[0];
    memset(r, 0, sizeof *r);
    r->n.app = app; r->n.id = nextId++; r->n.t = fig_now(); r->n.wall = time(NULL);
    snprintf(r->n.title, sizeof r->n.title, "%s", title ? title : "");
    snprintf(r->n.text, sizeof r->n.text, "%s", text ? text : "");
    r->tap = tap; r->ctx = ctx;
    if (data && n > 0) { r->hasData = true; memcpy(r->data, data, n > 32 ? 32 : n); }
    nrecs++; unread++; version++;
}

int fig_notes_count(void) { return nrecs; }
const fig_note_t *fig_note_at(int i) { return i >= 0 && i < nrecs ? &recs[i].n : NULL; }
int fig_note_find(uint32_t id) { for (int i = 0; i < nrecs; i++) if (recs[i].n.id == id) return i; return -1; }
uint32_t fig_notes_version(void) { return version; }
int fig_notes_unread(void) { return unread; }
void fig_notes_seen(void) { unread = 0; for (int i = 0; i < nrecs; i++) recs[i].waits = false; }

void fig_note_dismiss(int i)
{
    if (i < 0 || i >= nrecs) return;
    memmove(&recs[i], &recs[i + 1], (nrecs - i - 1) * sizeof(rec_t));
    nrecs--; version++;
    if (unread > nrecs) unread = nrecs;
}

void fig_notes_clear(void) { nrecs = 0; unread = 0; version++; }

static void run_tap(const fig_app_t *app, void (*tap)(void *), void *arg)
{
    if (tap) tap(arg);
    else if (app && app->on_open) app->on_open();
}

void fig_note_open(int i)
{
    if (i < 0 || i >= nrecs) return;
    rec_t r = recs[i];                                         // a copy: the tap may notify again
    static uint8_t data[32];                                   // the data the tap is handed lives here meanwhile
    memcpy(data, r.data, sizeof data);
    fig_note_dismiss(i);
    run_tap(r.n.app, r.tap, r.hasData ? data : r.ctx);
}

void fig_note_when(const fig_note_t *n, char *out, int len)
{
    if (n->wall > 1700000000) {
        struct tm tm;
        localtime_r(&n->wall, &tm);
        fig__clock_hm(&tm, out, (size_t)len, false);     // 12 or 24 h (sys/clock.c)
        return;
    }
    int s = (int)(fig_now() - n->t);
    if (s < 60) snprintf(out, len, TR("now"));
    else if (s < 3600) snprintf(out, len, "%d min", s / 60);
    else snprintf(out, len, "%d h", s / 3600);
}

// ----- the arriving card -----

static struct {
    const fig_app_t *app;
    char title[48], text[120];
    uint32_t id;                     // its kept copy
    bool on;
    double t;
    fig_spring_t y;                      // 0 hidden … 1 down
    bool down, moved;
    float x0, y0, dy;
} N;

static void card(const fig_app_t *app, const char *title, const char *text)
{
    N.app = app; N.id = nextId - 1;
    snprintf(N.title, sizeof N.title, "%s", title ? title : "");
    snprintf(N.text, sizeof N.text, "%s", text ? text : "");
    if (!N.on) fig_spring_init(&N.y, 0, FIG_SPRING_WEAR_EXPRESSIVE_DEFAULT_SPATIAL, 0.001f);
    fig_spring_to(&N.y, 1);
    N.on = true; N.t = 0; N.dy = 0;
    { extern void fig__leds_notify(const fig_app_t *app); fig__leds_notify(app); }
}

void fig_notify_with(const fig_app_t *app, const char *title, const char *text, void (*on_tap)(void *data), const void *data, int n)
{
    keep(app, title, text, on_tap, NULL, data, n);
    card(app, title, text);
    fig_sfx(FIG_SFX_NOTIFY);
}

void fig_notify(const fig_app_t *app, const char *title, const char *text, void (*on_tap)(void *ctx), void *ctx)
{
    fig_notify_with(app, title, text, NULL, NULL, 0);
    if (recs && nrecs) { recs[0].tap = on_tap; recs[0].ctx = ctx; }
}

static void hide(void) { fig_spring_to(&N.y, 0); }

// ----- the edge, while an important one waits -----

#define EDGE_W 12.0f                 // px, at its thickest
#define SWELL 1.3f                   // s it takes to get there, and to go
#define HOLD 0.4f
#define REST 4.0f                    // … and until it comes again
static struct {
    float at, k;                     // s since this swell began; 1, or on its way to 0: nobody has to look any more
    double here;                     // fig_now() until which it shows over whatever does: its first swell
} E;

extern const fig_screen_t FIG_SCREEN_FACE;
static bool waiting(void) { for (int i = 0; i < nrecs; i++) if (recs[i].waits) return true; return false; }
static bool on_the_clock(void)
{
    return fig_nav_top() == &FIG_SCREEN_FACE && !fig_nav_moving() && fig__home_page() == FIG_PAGE_FACE && !fig_dialog_any() && !fig_menu_up();
}
static void edge_step(float dt)
{
    const bool on = !fig_locked() && !fig_tour_on() && waiting() && (fig_now() < E.here || fig__hub_ringing() || on_the_clock());
    if (!on) {
        E.k = fig_locked() ? 0 : fmaxf(0, E.k - dt / 0.25f);
        if (E.k <= 0 || E.at >= 2 * SWELL + HOLD) E.at = E.k = 0;
        return;
    }
    E.k = fminf(1, E.k + dt / 0.25f);
    E.at += dt;
    if (E.at >= 2 * SWELL + HOLD + REST) E.at = 0;
}
float fig__edge_now(void)
{
    const float p = E.at < SWELL ? E.at / SWELL : E.at < SWELL + HOLD ? 1 : fmaxf(0, 1 - (E.at - SWELL - HOLD) / SWELL);
    return EDGE_W * E.k * p * p * (3 - 2 * p);
}
void fig__edge_draw(void)
{
    const float w = fig__edge_now();
    if (w > 0.05f) fig_rim_border(w, fig_theme_for_seed(fig_system_seed())->warning, 1);
}

uint32_t fig__note_important(const fig_app_t *app, const char *title, const char *text, void (*on_tap)(void *data), const void *data, int n, bool with_card)
{
    const uint32_t id = nextId;
    keep(app, title, text, on_tap, NULL, data, n);
    if (nextId == id) return 0;
    recs[0].waits = true;
    if (with_card && !fig_locked()) card(app, title, text);
    E.at = 0;
    E.here = fig_now() + 2 * SWELL + HOLD;
    return id;
}
void fig__note_looked_at(uint32_t id) { const int i = fig_note_find(id); if (i >= 0) recs[i].waits = false; }
void fig__note_over(uint32_t id)
{
    if (N.on && N.id == id) hide();
    fig_note_dismiss(fig_note_find(id));
}

void fig_notify_step(float dt)
{
    edge_step(dt);
    if (!N.on) return;
    N.t += dt;
    if (N.t > 4 && !N.down) hide();
    fig_spring_step(&N.y, dt);
    if (N.y.target == 0 && !fig_spring_moving(&N.y)) N.on = false;
}

// the card: x 39, 388 wide, under the TimeText, its top at 60 when down
static float card_h(void)
{
    const fig_text_layer_t *t = fig_text_layer(&FIG_TYPE_BODY_MEDIUM, N.text, 388 - 56 - 64, 2, FIG_TEXT_LEFT);
    return fmaxf(112, 22 + 32 + (t ? t->box_h : 32) + 22);
}

static float card_top(void) { return -card_h() - 10 + (60 + card_h() + 10) * N.y.value + fminf(0, N.dy); }

void fig_notify_draw(void)
{
    if (!N.on) return;
    fig__set_theme(fig_theme_for_seed(N.app ? fig_app_seed(N.app) : fig_system_seed()));
    const fig_theme_t *th = fig_theme();
    fig_xf_t f = FIG_XF_ID;
    float top = card_top(), h = card_h();
    fig_rrect(&f, 39, top, 388, h, 52, th->surfaceContainerHigh, 1);
    if (N.app && (N.app->icon_image || N.app->draw_icon)) fig_app_icon(&f, 1, N.app, 39 + 28 + 24, top + h / 2, 48);
    else { fig_circle(&f, 39 + 28 + 24, top + h / 2, 24, th->primaryContainer, 1); fig_icon(&f, N.app ? N.app->icon : FIG_ICON_INFO, 39 + 52, top + h / 2, 28, th->onPrimaryContainer, 1); }
    float tx = 39 + 28 + 48 + 16;
    fig_layer(fig_text_layer(&FIG_TYPE_TITLE_SMALL, N.title, 388 - 56 - 64, 1, FIG_TEXT_LEFT), &f, tx, top + 22, th->tertiary, 1);
    fig_layer(fig_text_layer(&FIG_TYPE_BODY_MEDIUM, N.text, 388 - 56 - 64, 2, FIG_TEXT_LEFT), &f, tx, top + 22 + 32, th->onSurface, 1);
    fig__set_theme(NULL);
}

void fig_notify_touch_cancel(void) { N.down = false; N.dy = 0; }

bool fig_notify_touch(bool on, float x, float y)
{
    if (on && !N.down) {
        if (!N.on || N.y.target == 0) return false;
        float top = card_top();
        if (y < top || y > top + card_h() || x < 39 || x > 427) return false;
        N.down = true; N.moved = false; N.x0 = x; N.y0 = y; N.dy = 0;
    }
    if (!N.down) return false;
    if (on) {
        N.dy = y - N.y0;
        if (fabsf(N.dy) > 16 || fabsf(x - N.x0) > 16) N.moved = true;
        return true;
    }
    N.down = false;
    if (N.dy < -40) { N.y.value += N.dy / (60 + card_h() + 10); N.dy = 0; hide(); return true; }   // swiped up (kept in the list)
    N.dy = 0;
    if (!N.moved) {
        hide(); fig_sfx(FIG_SFX_CLICK);
        int i = fig_note_find(N.id);
        if (i >= 0) fig_note_open(i);
        else if (N.app && N.app->on_open) N.app->on_open();    // already cleared from the list: its app
    }
    return true;
}

bool fig_notify_showing(void) { return N.on; }
