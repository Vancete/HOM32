// The screen's brightness, 1…8. It is what the user chose and nothing changes it by itself: not a rest, not the screen
// about to go off. Unless they want it by the hour: a curve of eight points, one every three hours, with straight lines
// between them (Settings › Display › By the hour), which follows the clock. Chosen by hand meanwhile (quick settings,
// Settings) it stays so until the curve's next point.
//
// The settings: bright, the user's; bright.day, the curve, a digit a point from midnight; bright.hours, "1" while it goes
// by it. Without a time (the clock never set) the user's holds.
#include "sem.h"
#include "fig_device.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "board.h"
#include "esp_heap_caps.h"
#include "fig_clock.h"
#include "fig_hw.h"
#include "fig_os.h"
#include "settings.h"
#include "figos.h"

#define LEVELS 8
#define POINTS 8                         // one every three hours
#define EACH_H 3
#define EACH_S (EACH_H * 3600)
#define WAS 12                           // a curve kept by an earlier version: a point every two hours
#define GLIDE 0.5f                       // the curve's own changes: the whole range in 2 s
#define HELD_LEAST_S (30 * 60)           // chosen by hand it lasts this long at least

static int chosen = LEVELS, held;        // the user's; by hand while it goes by the hour (0: nothing held)
static time_t heldTo;
static bool byHour;
static uint8_t day[POINTS] = { 2, 1, 3, 7, 8, 8, 6, 4 };   // low at night, until they draw their own
static float level = LEVELS;             // what it is now
static float sent = -1;                  // what the panel was last told, 0…1
static int sentPct = -1;
static int tryLevel;                     // a point under the finger, shown as bright as it says
static double tryTill, lastStep;

static int clampl(int v) { return v < 1 ? 1 : v > LEVELS ? LEVELS : v; }
static bool running(void) { return byHour && fig__clock_known(); }
/// The curve at an hour, 0…24.
static float curve(float h)
{
    const int i = (int)(h / EACH_H);
    const float t = h / EACH_H - i, a = day[i % POINTS], b = day[(i + 1) % POINTS];
    return a + (b - a) * t;
}
static float hour_now(void)
{
    struct tm tm;
    fig__clock_now(&tm);
    return tm.tm_hour + tm.tm_min / 60.0f + tm.tm_sec / 3600.0f;
}

static void work_out(void)
{
    if (!running()) { held = 0; level = chosen; return; }
    const time_t t = time(NULL);
    if (held && (t >= heldTo || heldTo - t > EACH_S + HELD_LEAST_S)) held = 0;       // (the clock was put back: not for hours)
    level = held ? held : curve(hour_now());
}
/// The panel told, at once or by a step of the way there.
static void tell(float most)
{
    const float to = (tryLevel ? tryLevel : level) / LEVELS;
    sent = sent < 0 || fabsf(to - sent) <= most ? to : sent + (to > sent ? most : -most);
    const int pct = (int)roundf(sent * 100);
    if (pct == sentPct) return;
    sentPct = pct;
    board_brightness(pct);
}

void fig__brightness_init(void)
{
    char b[WAS + 2];
    if (settings_get("bright", b, sizeof b)) chosen = atoi(b);
    if (chosen < 1 || chosen > LEVELS) chosen = LEVELS;
    byHour = settings_get("bright.hours", b, sizeof b) && b[0] == '1';
    const int n = settings_get("bright.day", b, sizeof b) ? (int)strspn(b, "12345678") : 0;
    if (n == POINTS && !b[n]) for (int i = 0; i < POINTS; i++) day[i] = (uint8_t)(b[i] - '0');
    if (n == WAS && !b[n]) for (int i = 0; i < POINTS; i++) { const int j = i * WAS / POINTS; day[i] = (uint8_t)(i % 2 ? (b[j] + b[(j + 1) % WAS] + 1) / 2 - '0' : b[j] - '0'); }
    sentPct = -1;
    work_out(); tell(1);
}

/// Each frame with the screen on.
void fig__brightness_step(double tn)
{
    static time_t was;
    const float dt = lastStep ? (float)(tn - lastStep) : 0;
    const time_t t = time(NULL);
    lastStep = tn;
    if (tryLevel && tn > tryTill) tryLevel = 0;
    if (t != was) { was = t; work_out(); }
    tell(tryLevel ? 1 : fminf(dt, 0.1f) * GLIDE);
}
/// The screen on again: as bright as it should be by now, at once.
void fig__brightness_wake(double tn) { tryLevel = 0; lastStep = tn; work_out(); tell(1); }

int fig_brightness(void) { return clampl((int)roundf(level)); }
void fig_brightness_preview(int v)
{
    v = clampl(v);
    if (running()) {
        const int left = EACH_S - (int)(hour_now() * 3600) % EACH_S;
        held = v; heldTo = time(NULL) + left + (left < HELD_LEAST_S ? EACH_S : 0);
    } else chosen = v;
    tryLevel = 0;
    work_out(); tell(1);
}
void fig_brightness_set(int v)
{
    fig_brightness_preview(v);
    if (running()) return;                                  // (the user's own stays for when the curve is turned off)
    char b[8];
    snprintf(b, sizeof b, "%d", chosen);
    settings_set("bright", b);
}

bool fig__brightness_by_hour(void) { return byHour; }
static void by_hour_set(bool on)
{
    byHour = on; held = 0;
    settings_set("bright.hours", on ? "1" : NULL);
    work_out();                                             // (the step glides there)
}
static void day_save(void)
{
    char b[POINTS + 1];
    for (int i = 0; i < POINTS; i++) b[i] = (char)('0' + day[i]);
    b[POINTS] = 0;
    settings_set("bright.day", b);
    work_out();
}
/// How it goes now, in words: the row's second line, and what the page says over its curve.
void fig__brightness_words(char *out, size_t n)
{
    if (!byHour) { snprintf(out, n, TRC("hours", "Off")); return; }
    if (!fig__clock_known()) { snprintf(out, n, TR("Waiting for the time")); return; }
    if (!held) { snprintf(out, n, TR("Now %d of %d"), fig_brightness(), LEVELS); return; }
    char hm[12];
    struct tm tm;
    const time_t t = heldTo;
    localtime_r(&t, &tm);
    fig__clock_hm(&tm, hm, sizeof hm, true);
    snprintf(out, n, TR("%d of %d until %s"), held, LEVELS, hm);
}

// ----- the page: the day from left to right, a point every three hours. A finger draws it: the point under it takes its
// height, and so do those it passes. A tap sets one. The screen shows how bright the point is while it's touched. -----

#define C FIG_REF_C
#define COLS (POINTS + 1)                // midnight at both ends, the same point
#define DX 45.0f
#define X0 (C - DX * POINTS / 2)
#define BASE (FIG_EDGE_TOP - 42)         // the curve's foot
#define DY ((BASE - 122) / LEVELS)       // a level
#define TOP (BASE - DY * LEVELS)
#define WORDS_Y 62.0f
#define DOT 6.0f
#define DOT_HELD 13.0f
#define SHOWN_S 1.5f                     // a point set by a tap or the knob: its hour and level stay this long

extern const fig_screen_t FIG_SCREEN_BRIGHT_HOURS;
typedef struct {
    fig_spring_t v[POINTS], big[POINTS]; // each point's level as drawn, and how big its dot is
    bool mv[POINTS];
    int sel;                             // the point touched last
    bool in, drag, changed, showing;     // showing: a point's hour and level, over the curve
    float x0, y0, fx, fy;                // where the finger came down, where it was last
    double shownTill, openedAt, clickAt;
} page_t;
static page_t *P;

static float col_x(int c) { return X0 + DX * c; }
static bool on_curve(float x, float y) { return x > X0 - 24 && x < col_x(POINTS) + 24 && y > TOP - 24 && y < BASE + 30; }
static int col_at(float x) { const int c = (int)roundf((x - X0) / DX); return c < 0 ? 0 : c > POINTS ? POINTS : c; }
static int level_at(float y) { return clampl((int)roundf((BASE - y) / DY)); }

static void hold(int i)
{
    for (int k = 0; k < POINTS; k++) fig_spring_to(&P->big[k], k == i ? 1 : 0);
}
/// A point given a level: kept in the curve at once, saved when the finger lifts.
static void point_set(int i, int l, float shown)
{
    fig_spring_to(&P->v[i], shown);
    const bool moved = day[i] != l;
    if ((moved || i != P->sel) && fig_now() - P->clickAt > 0.05) { P->clickAt = fig_now(); fig_sfx(FIG_SFX_CLICK); }
    P->sel = i; P->showing = true;
    if (moved) { day[i] = (uint8_t)l; P->changed = true; }
    tryLevel = l; tryTill = fig_now() + SHOWN_S;
}
static void point_done(void)
{
    for (int i = 0; i < POINTS; i++) fig_spring_to(&P->v[i], day[i]);
    P->shownTill = fig_now() + SHOWN_S;
    if (P->changed) { P->changed = false; day_save(); }
}
/// The finger now at (x, y): the points from where it was to here take the line's height.
static void draw_to(float x, float y)
{
    const int a = col_at(P->fx), b = col_at(x), d = b > a ? 1 : -1;
    for (int c = a; c != b; c += d) {
        const float t = fabsf(x - P->fx) > 1 ? (col_x(c) - P->fx) / (x - P->fx) : 0, yy = P->fy + (y - P->fy) * fminf(fmaxf(t, 0), 1);
        point_set(c % POINTS, level_at(yy), level_at(yy));
    }
    point_set(b % POINTS, level_at(y), fminf(fmaxf((BASE - y) / DY, 0.6f), LEVELS + 0.4f));
    hold(b % POINTS);
    P->fx = x; P->fy = y;
}
/// The knob: the point touched last, a level a detent.
static bool turned(void *ctl, int d)
{
    const int l = clampl(day[P->sel] + fig_rotary_for(d, LEVELS));
    if (P->drag || l == day[P->sel]) return false;
    point_set(P->sel, l, l); hold(P->sel); point_done();
    fig_rotary_level((l - 1) / (float)(LEVELS - 1));
    return true;
}

static void enter(void)
{
    if (!P) P = heap_caps_calloc(1, sizeof *P, MALLOC_CAP_SPIRAM);
    if (!P) return;
    for (int i = 0; i < POINTS; i++) {
        fig_spring_init(&P->v[i], day[i], FIG_SPRING_WEAR_EXPRESSIVE_FAST_SPATIAL, 0.01f);
        fig_spring_init(&P->big[i], 0, FIG_SPRING_WEAR_FAST_EFFECTS, 0.01f);
        P->mv[i] = false;
    }
    P->sel = fig__clock_known() ? (int)roundf(hour_now() / EACH_H) % POINTS : POINTS / 2;
    P->in = P->drag = P->changed = P->showing = false; P->shownTill = 0; P->openedAt = fig_now();
}
/// Each frame, from the frame loop: its memory given back once it has left the stack.
void fig__brightness_sweep(void)
{
    if (!P || fig_nav_has(&FIG_SCREEN_BRIGHT_HOURS) || fig_nav_moving()) return;   // (one leaving is still drawn)
    if (P->changed) day_save();                             // (it left under a finger: the screen went off)
    heap_caps_free(P); P = NULL;
}
static void step(float dt)
{
    if (!P) return;
    fig_rotary_offer(P, turned);
    if (P->drag) tryTill = fig_now() + SHOWN_S;             // (a finger that stays still)
    P->showing = P->drag || fig_now() < P->shownTill;
    if (!P->showing) hold(-1);
    for (int i = 0; i < POINTS; i++) {
        const bool a = fig_spring_step(&P->v[i], dt), b = fig_spring_step(&P->big[i], dt);
        P->mv[i] = a || b;
    }
}

static void still(const fig_xf_t *f, float a)
{
    const fig_theme_t *th = fig_theme();
    for (int q = 0; q <= 4; q++) {                          // the hours: midnight, six, noon, six, midnight
        char s[8];
        if (fig__clock_24h()) snprintf(s, sizeof s, "%d", q * 6);
        else snprintf(s, sizeof s, "%d%s", q % 2 ? 6 : 12, q % 4 < 2 ? "am" : "pm");
        fig_text_c(&FIG_TYPE_BODY_SMALL, s, f, col_x(q * 6 / EACH_H), BASE + 6, th->onSurfaceVariant, a);
    }
    FIG_SEM(if (a > 0.5f) host_sem_target("the curve", FIG_X(f, X0 - 24), FIG_Y(f, TOP - 24), FIG_X(f, col_x(POINTS) + 24), FIG_Y(f, BASE + 30)));
}

static void moving(const fig_xf_t *f, float a)
{
    if (!P) return;
    const fig_theme_t *th = fig_theme();
    const fig_color_t line = byHour ? th->primary : th->outline, fill = byHour ? th->primaryContainer : th->surfaceContainer;
    float xy[2 * (COLS + 2)];
    for (int c = 0; c < COLS; c++) { xy[2 * c] = FIG_X(f, col_x(c)); xy[2 * c + 1] = FIG_Y(f, BASE - DY * P->v[c % POINTS].value); }
    xy[2 * COLS] = FIG_X(f, col_x(POINTS)); xy[2 * COLS + 1] = FIG_Y(f, BASE);
    xy[2 * COLS + 2] = FIG_X(f, X0); xy[2 * COLS + 3] = FIG_Y(f, BASE);
    fig_gfx_fill_poly(xy, COLS + 2, fill, a);
    if (running()) {                                        // now, a step a minute
        const float h = floorf(hour_now() * 60) / 60, x = roundf(X0 + DX * h / EACH_H), t = h / EACH_H - (int)(h / EACH_H);
        const float v = P->v[(int)(h / EACH_H) % POINTS].value * (1 - t) + P->v[((int)(h / EACH_H) + 1) % POINTS].value * t;
        fig_gfx_line(FIG_X(f, x), FIG_Y(f, BASE - DY * v), FIG_X(f, x), FIG_Y(f, BASE), FIG_STROKE_MARK * f->k, th->tertiary, a);
    }
    fig_gfx_polyline(xy, COLS, FIG_STROKE_MARK * f->k, line, a);
    for (int c = 0; c < COLS; c++) {
        const float g = P->big[c % POINTS].value;
        fig_circle(f, col_x(c), BASE - DY * P->v[c % POINTS].value, DOT + (DOT_HELD - DOT) * g, fig_color_mix(line, th->onSurface, g), a);
    }
    char s[48];
    if (P->showing) {
        char hm[12];
        const struct tm tm = { .tm_hour = P->sel * EACH_H };
        fig__clock_hm(&tm, hm, sizeof hm, true);
        snprintf(s, sizeof s, TR("%s · %d of %d"), hm, day[P->sel], LEVELS);
    } else if (byHour) fig__brightness_words(s, sizeof s);
    else snprintf(s, sizeof s, "%s", TR("By the hour"));
    fig_text_c(&FIG_TYPE_TITLE_MEDIUM, s, f, C, WORDS_Y, th->onSurface, a);
}
static int boxes(int b[][4], int max)
{
    if (!P) return 0;
    int lo = COLS, hi = -1, n = 0;
    for (int c = 0; c < COLS; c++) if (P->mv[c % POINTS]) { if (c < lo) lo = c; hi = c; }
    if (hi < 0 || max < 2) return 0;
    lo = lo > 0 ? lo - 1 : 0; hi = hi < POINTS ? hi + 1 : POINTS;             // (the lines to its neighbours)
    const int curveBox[4] = { (int)(col_x(lo) - DOT_HELD - 3), (int)(TOP - DOT_HELD - 14), (int)(col_x(hi) + DOT_HELD + 3), (int)(BASE + 4) };
    const int words[4] = { 40, (int)WORDS_Y - 2, 426, (int)WORDS_Y + 42 };
    memcpy(b[n++], curveBox, sizeof curveBox); memcpy(b[n++], words, sizeof words);
    return n;
}

static void press(float x, float y, bool d)
{
    if (!P) return;
    if (d) { P->in = on_curve(x, y); P->x0 = x; P->y0 = y; if (P->in) fig_rotary_focus(P); }
}
static void tap(float x, float y)
{
    if (!P || !on_curve(x, y) || fig_now() - P->openedAt < 0.5) return;       // (a stray touch as the page opens)
    const int i = col_at(x) % POINTS, l = level_at(y);
    point_set(i, l, l); hold(i); point_done();
}
static bool drag(int phase, int axis, float dx, float dy, float v)
{
    if (!P) return false;
    if (phase == FIG_DRAG_BEGIN) {
        if (!P->in) return false;
        P->drag = true;
        P->fx = P->x0; P->fy = P->y0;                       // (from where it came down)
    }
    if (!P->drag) return false;
    if (phase == FIG_DRAG_END) { P->drag = false; point_done(); return true; }
    draw_to(P->x0 + dx, P->y0 + dy);
    return true;
}
static bool claim(float x, float y) { return on_curve(x, y); }

static const char *edge(int *icon, bool *tonal) { (void)icon; *tonal = byHour; return byHour ? TRC("hours", "Turn off") : TR("Turn on"); }
static void edge_tap(void) { by_hour_set(!byHour); }

const fig_screen_t FIG_SCREEN_BRIGHT_HOURS = { .name = "by the hour", .time = true, .enter = enter, .step = step, .draw = still,
                                               .draw_moving = moving, .moving_boxes = boxes, .press = press, .tap = tap, .drag = drag,
                                               .swipe_claim = claim, .edge_action = edge, .edge_tap = edge_tap };
