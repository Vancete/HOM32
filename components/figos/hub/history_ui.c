// A device's values over time (history.h), and Settings › History.
//
// The chart shows one value: the last 24 hours as a line (a mean every ten minutes, with the value now at its end), 7 days as
// a band from each two hours' lowest to their highest, or 30 days as a bar a day, the same. Its top bar's blind is the period, its EdgeButton the device's
// next value, and a finger on it reads the value under it. Where nothing was heard the line is cut.
#include "hub.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "../sys/fig_clock.h"
#include "esp_heap_caps.h"
#include "history.h"

#define X0 80.0f                         // the curve's box; its scale is written left of it
#define X1 430.0f
#define TOP 166.0f
#define BASE (FIG_EDGE_TOP - 37)
#define WORDS_Y 68.0f                    // the value, and under it when, or the lowest and highest
#define UNDER_Y 114.0f
#define DAY_S 86400
#define JOIN 3                           // this many means missing don't cut the line: a sensor that slept through them
#define SHOWN_S 1.5                      // what a tap read stays this long
#define CHUNK 32                         // a line's points drawn at once (the shapes keep that many on the stack)

typedef struct {
    char id[24];
    uint16_t what;
    int days;                            // 1, 7 or 30
    int n;                               // the columns, each `each` seconds, the first from `from` on
    int16_t lo[HIST_DAY], hi[HIST_DAY];
    time_t from;
    int each, any;                       // any: how many columns have something
    float y0, y1, ys, least, most;       // the scale and its step; the lowest and highest shown
    float now;                           // NAN: not known
    uint32_t ver, things, lang;
    int minute;
    bool in, held;                       // the finger came down on the curve; it's there
    int sel;                             // the column read; -1: none
    float x, x0;                         // the finger now, and where it came down
    double till;
    fig_top_bar_t bar;
    float xy[4 * (HIST_DAY + 2)];
} page_t;
static page_t *P;
extern const fig_screen_t FIG_SCREEN_HISTORY;

static const uint16_t WHATS[] = { FIG_THING_TEMPERATURE, FIG_THING_HUMIDITY, FIG_THING_POWER };
#define NWHAT (int)(sizeof WHATS / sizeof WHATS[0])
static const char *what_name(int what) { return what == FIG_THING_TEMPERATURE ? TR("Temperature") : what == FIG_THING_HUMIDITY ? TR("Humidity") : TR("Power"); }
void hist_words(int what, float v, char *out, int n)
{
    if (what == FIG_THING_TEMPERATURE) snprintf(out, n, "%.1f\xC2\xB0", v);
    else if (what == FIG_THING_HUMIDITY) snprintf(out, n, "%d %%", (int)lroundf(v));
    else snprintf(out, n, fabsf(v) < 9.95f ? "%.1f W" : "%.0f W", v);
}
static void range_words(int what, float lo, float hi, char *out, int n)
{
    char a[16], b[16];
    hist_words(what, lo, a, sizeof a); hist_words(what, hi, b, sizeof b);
    if (!strcmp(a, b)) snprintf(out, n, "%s", a); else snprintf(out, n, "%s \xE2\x80\x93 %s", a, b);
}

// ----- what it shows -----

static float value_now(const fig_thing_t *t, int what)
{
    if (!t || !t->reachable || !(t->has & what)) return NAN;
    return what == FIG_THING_TEMPERATURE ? t->temperature : what == FIG_THING_HUMIDITY ? t->humidity : t->power;
}
static void into(int c, int16_t lo, int16_t hi)
{
    if (c < 0 || c >= P->n || lo == HIST_NONE) return;
    if (P->lo[c] == HIST_NONE) P->any++;
    if (P->lo[c] == HIST_NONE || lo < P->lo[c]) P->lo[c] = lo;
    if (P->hi[c] == HIST_NONE || hi > P->hi[c]) P->hi[c] = hi;
}
/// The scale: steps of 1, 2 or 5, four of them at most, and never so close that a tenth of a degree fills the glass.
static void scale(void)
{
    static const float STEP[] = { 0.5f, 1, 2, 5, 10, 20, 50, 100, 200, 500, 1000, 2000 };
    const float room = P->what == FIG_THING_TEMPERATURE ? 2 : P->what == FIG_THING_HUMIDITY ? 10 : 20;
    float lo = P->least, hi = P->most;
    if (P->what == FIG_THING_POWER) { lo = fminf(lo, 0); hi = fmaxf(hi, lo + room); }
    else if (hi - lo < room) { const float m = (lo + hi) / 2; lo = m - room / 2; hi = m + room / 2; }
    for (int i = 0; i < (int)(sizeof STEP / sizeof STEP[0]); i++) {
        P->ys = STEP[i];
        P->y0 = floorf(lo / P->ys) * P->ys; P->y1 = ceilf(hi / P->ys) * P->ys;
        if (P->y1 - P->y0 < 4.5f * P->ys) break;
    }
}
static void load(void)
{
    const time_t now = time(NULL);
    uint32_t last = 0;
    P->ver = hist_version(); P->things = fig_things_version(); P->minute = (int)(now / 60);
    P->any = 0;
    P->now = value_now(fig_thing(P->id), P->what);
    for (int i = 0; i < HIST_DAY; i++) P->lo[i] = P->hi[i] = HIST_NONE;
    if (P->days == 1) {
        int16_t v[HIST_DAY];
        P->n = HIST_DAY; P->each = HIST_SLOT_S;
        const uint32_t first = (uint32_t)(now / HIST_SLOT_S) - HIST_DAY;
        P->from = (time_t)first * HIST_SLOT_S;
        if (hist_day(P->id, P->what, v, &last)) for (int i = 0; i < HIST_DAY; i++) into((int)(last - (uint32_t)(HIST_DAY - 1 - i) - first), v[i], v[i]);
    } else {
        const int hours = P->days * 24;
        struct tm tm;
        localtime_r(&now, &tm);
        const int today = tm.tm_hour * 3600 + tm.tm_min * 60 + tm.tm_sec;                 // (its columns begin at midnight, here)
        P->each = P->days == 7 ? 2 * 3600 : DAY_S;
        P->n = P->days * DAY_S / P->each;
        P->from = now - today + (today / P->each + 1) * P->each - P->days * DAY_S;
        int16_t (*const v)[2] = heap_caps_malloc((size_t)hours * sizeof *v, MALLOC_CAP_SPIRAM);
        if (v && hist_hours(P->id, P->what, v, hours, &last)) for (int i = 0; i < hours; i++) {
            const int64_t at = (int64_t)(last - (uint32_t)(hours - 1 - i)) * 3600 - (int64_t)P->from;
            if (at >= 0) into((int)(at / P->each), v[i][0], v[i][1]);
        }
        heap_caps_free(v);
    }
    P->least = 1e9f; P->most = -1e9f;
    for (int i = 0; i < P->n; i++) if (P->lo[i] != HIST_NONE) { P->least = fminf(P->least, hist_value(P->what, P->lo[i])); P->most = fmaxf(P->most, hist_value(P->what, P->hi[i])); }
    if (P->any && !isnan(P->now)) { P->least = fminf(P->least, P->now); P->most = fmaxf(P->most, P->now); }
    if (P->any) scale();
}

static float col_x(int c) { return X0 + (c + 0.5f) * (X1 - X0) / P->n; }
static float y_of(float v) { return BASE - (BASE - TOP) * (v - P->y0) / (P->y1 - P->y0); }
/// The column under x, or the nearest one beside it that has something; -1: none near.
static int col_at(float x)
{
    const int c = (int)floorf((x - X0) / (X1 - X0) * P->n), near = P->n / 20 + 1;
    for (int d = 0; d <= near; d++) for (int s = -1; s <= 1; s += 2) { const int k = c + s * d; if (k >= 0 && k < P->n && P->lo[k] != HIST_NONE) return k; }
    return -1;
}

// ----- the top bar: the periods there are -----

static const int DAYS[] = { 1, 7, 30 };
static int periods(void) { return hist_days() == 30 ? 3 : hist_days() == 7 ? 2 : 1; }
static const char *period_name(int days) { return days == 1 ? TR("24 hours") : days == 7 ? TR("7 days") : TR("30 days"); }
static void period_item(int i, fig_menu_item_t *out) { *out = (fig_menu_item_t){ .label = period_name(DAYS[i]), .icon = -1, .checked = P && P->days == DAYS[i] }; }
static void period_pick(int i) { if (P) { P->days = DAYS[i]; P->sel = -1; load(); } }
static const fig_menu_t PERIODS = { .app = &HUB_APP, .title = TRN("How long"), .count = periods, .item = period_item, .pick = period_pick };
static const fig_top_bar_t *bar(void)
{
    if (!P) return NULL;
    const bool some = periods() > 1;
    P->bar = (fig_top_bar_t){ .n = 2, .slot = { { .kind = some ? FIG_SLOT_BLIND : FIG_SLOT_STATUS, .icon = some ? FIG_ICON_BAR_CHART : -1, .label = period_name(P->days),
                                                  .menu = some ? &PERIODS : NULL, .a11y = "The period" }, { .kind = FIG_SLOT_TIME } } };
    return &P->bar;
}

// ----- the page -----

static int whats_of(const fig_thing_t *t)
{
    int w = t ? t->has & HIST_WHATS : 0;                       // (one that hasn't spoken since the start has what was kept)
    for (int i = 0; t && i < NWHAT; i++) if (hist_any(t->id, WHATS[i])) w |= WHATS[i];
    return w;
}
static int next_what(void)
{
    const int w = whats_of(fig_thing(P->id));
    int at = 0;
    while (at < NWHAT - 1 && WHATS[at] != P->what) at++;
    for (int k = 1; k < NWHAT; k++) if (w & WHATS[(at + k) % NWHAT]) return WHATS[(at + k) % NWHAT];
    return 0;
}
static void enter(void) { if (P) { P->sel = -1; P->held = false; load(); } }
static void step(float dt)
{
    (void)dt;
    if (!P) return;
    if (!fig_thing(P->id)) { if (fig_nav_top() == &FIG_SCREEN_HISTORY && !fig_nav_moving() && !fig_dialog_any()) fig_nav_back(); return; }
    if (P->ver != hist_version() || P->things != fig_things_version() || P->minute != (int)(time(NULL) / 60)) {
        if (P->days > hist_days() && hist_days()) P->days = hist_days();
        load();
    }
    if (P->held) P->sel = col_at(P->x);
    else if (P->sel >= 0 && fig_now() > P->till) P->sel = -1;
}

static void line(const fig_xf_t *f, float a, const float *xy, int n, fig_color_t c, float w)
{
    if (n == 1) { fig_gfx_line(xy[0], xy[1], xy[0] + 0.1f, xy[1], w * f->k, c, a); return; }      // (through f; figos-lint: allow)
    for (int i = 0; i < n - 1; i += CHUNK) fig_gfx_polyline(xy + 2 * i, n - i < CHUNK + 1 ? n - i : CHUNK + 1, w * f->k, c, a);      // (through f; figos-lint: allow)
}
/// A day's bar, from its lowest to its highest.
static void day_bar(const fig_xf_t *f, float a, int c, fig_color_t col)
{
    const float top = y_of(hist_value(P->what, P->hi[c])), h = fmaxf(y_of(hist_value(P->what, P->lo[c])) - top, FIG_STROKE_MARK), w = FIG_STROKE_TRACK;
    fig_rrect(f, col_x(c) - w / 2, top, w, h, fminf(w, h) / 2, col, a);
}
/// Columns a…b, all of one stretch: the day's line, or the week's band.
static void stretch(const fig_xf_t *f, float a, int from, int to, bool toNow)
{
    const fig_theme_t *th = fig_theme();
    float *const xy = P->xy;
    int n = 0;
    if (P->days == 1) {
        for (int c = from; c <= to; c++) if (P->lo[c] != HIST_NONE) { xy[2 * n] = FIG_X(f, col_x(c)); xy[2 * n++ + 1] = FIG_Y(f, y_of(hist_value(P->what, P->lo[c]))); }
        if (toNow) { xy[2 * n] = FIG_X(f, X1); xy[2 * n++ + 1] = FIG_Y(f, y_of(P->now)); }
        if (P->what == FIG_THING_POWER && n > 1) {             // (watts are an amount from zero: filled down to it)
            const float foot = FIG_Y(f, y_of(0));
            xy[2 * n] = xy[2 * n - 2]; xy[2 * n + 1] = foot; xy[2 * n + 2] = xy[0]; xy[2 * n + 3] = foot;
            fig_gfx_fill_poly(xy, n + 2, th->primaryContainer, a);      // (through f; figos-lint: allow)
        }
        line(f, a, xy, n, th->primary, FIG_STROKE_MARK);
        return;
    }
    const float half = FIG_STROKE_MARK / 2;                    // (a stretch that didn't move is still a line)
    for (int c = from; c <= to; c++) { xy[2 * n] = FIG_X(f, col_x(c)); xy[2 * n++ + 1] = FIG_Y(f, y_of(hist_value(P->what, P->hi[c])) - half); }
    for (int c = to; c >= from; c--) { xy[2 * n] = FIG_X(f, col_x(c)); xy[2 * n++ + 1] = FIG_Y(f, y_of(hist_value(P->what, P->lo[c])) + half); }
    if (from == to) { fig_gfx_line(xy[0], xy[1], xy[2], xy[3], FIG_STROKE_MARK * f->k, th->primary, a); return; }      // (through f; figos-lint: allow)
    fig_gfx_fill_poly(xy, n, th->primary, a);      // (through f; figos-lint: allow)
}
static void marks(const fig_xf_t *f, float a)
{
    const fig_theme_t *th = fig_theme();
    const fig_text_style_t *st = &FIG_TYPE_BODY_EXTRA_SMALL;
    const time_t end = P->from + (time_t)P->n * P->each;
    char s[32];
    for (float v = P->y0; v < P->y1 + P->ys / 2; v += P->ys) {
        snprintf(s, sizeof s, P->what != FIG_THING_TEMPERATURE ? "%.0f" : P->ys < 1 ? "%.1f\xC2\xB0" : "%.0f\xC2\xB0", v);
        fig_text(st, s, f, X0 - FIG_SPACE_XS - fig_text_width(st, s), y_of(v) - st->line / 2, th->onSurfaceVariant, a);
        fig_divider(f, a * 0.6f, X0, y_of(v), X1 - X0);       // (it stays behind the curve)
    }
    struct tm tm;
    localtime_r(&P->from, &tm);
    tm.tm_hour = tm.tm_min = tm.tm_sec = 0; tm.tm_isdst = -1;
    for (int k = 0; k < 40; k++) {                             // the day: every six hours. A week: its days, each in its middle. A month: every seven days
        struct tm m = tm;
        if (P->days == 1) m.tm_hour = 6 * k; else m.tm_mday += k;
        const time_t t = mktime(&m);
        const float x = X0 + (float)(t - P->from) / (float)(end - P->from) * (X1 - X0), day = (X1 - X0) / P->days;
        if (t >= end) break;
        if (P->days == 1) {
            if (x < X0 + 4 || x > X1 - 4) continue;
            if (fig__clock_24h()) snprintf(s, sizeof s, "%d", m.tm_hour); else snprintf(s, sizeof s, "%d%s", m.tm_hour % 12 ? m.tm_hour % 12 : 12, m.tm_hour < 12 ? "am" : "pm");
            fig_text_c(st, s, f, x, BASE + FIG_SPACE_XS, th->onSurfaceVariant, a);
        } else {
            fig__clock_day(&m, s, sizeof s);
            char *const date = strchr(s, ' ');
            if (P->days == 30) { if ((end - t + DAY_S / 2) / DAY_S % 7 == 4 && date && x > X0) fig_text_c(st, date + 1, f, x + day / 2, BASE + FIG_SPACE_XS, th->onSurfaceVariant, a); continue; }
            if (date) *date = 0;
            if (x + day / 2 > X0 + 14 && x + day / 2 < X1 - 6) fig_text_c(st, s, f, x + day / 2, BASE + FIG_SPACE_XS, th->onSurfaceVariant, a);
        }
    }
}
static void draw(const fig_xf_t *f, float a)
{
    if (!P) return;
    const fig_theme_t *th = fig_theme();
    if (!P->any) {
        const char *s = !hist_days() ? TR("Nothing is kept now. Settings, History.") : !hist_kept(P->id) ? TR("Its values aren\xE2\x80\x99t kept. Settings, History.")
                        : P->days == 1 ? TR("Nothing yet: a value is kept every ten minutes.") : TR("Nothing yet: the lowest and highest are kept every hour.");
        const fig_text_layer_t *l = fig_text_layer(&FIG_TYPE_BODY_MEDIUM, s, 320, 4, FIG_TEXT_CENTER);
        if (l) fig_layer(l, f, FIG_REF_C - 160, (UNDER_Y + FIG_EDGE_TOP - l->box_h) / 2, th->onSurfaceVariant, a);
        return;
    }
    marks(f, a);
    const int join = P->days == 1 ? JOIN : 0;
    for (int c = 0; c < P->n; c++) {
        if (P->lo[c] == HIST_NONE) continue;
        if (P->days == 30) { day_bar(f, a, c, th->primary); continue; }
        int to = c;
        for (int k = c + 1; k < P->n && k - to <= join + 1; k++) if (P->lo[k] != HIST_NONE) to = k;
        stretch(f, a, c, to, P->days == 1 && !isnan(P->now) && P->n - to <= join + 1);
        c = to;
    }
}
static void moving(const fig_xf_t *f, float a)
{
    if (!P) return;
    const fig_theme_t *th = fig_theme();
    char s[48], u[48] = "";
    if (P->sel >= 0) {
        const float lo = hist_value(P->what, P->lo[P->sel]), hi = hist_value(P->what, P->hi[P->sel]), x = roundf(col_x(P->sel));
        const time_t t = P->from + (time_t)P->sel * P->each + (P->days == 30 ? DAY_S / 2 : 0);      // (a day by its noon: summer time moves its midnight)
        struct tm tm;
        char hm[12];
        localtime_r(&t, &tm);
        fig__clock_hm(&tm, hm, sizeof hm, true);
        if (P->days == 1) snprintf(u, sizeof u, "%s", hm);
        else fig__clock_day(&tm, u, sizeof u);
        if (P->days == 7) { const int n = (int)strlen(u); snprintf(u + n, sizeof u - (size_t)n, ", %s", hm); }
        range_words(P->what, lo, hi, s, sizeof s);
        fig_gfx_line(FIG_X(f, x), FIG_Y(f, TOP - 6), FIG_X(f, x), FIG_Y(f, BASE), FIG_STROKE_HAIRLINE * f->k, th->tertiary, a);      // (through f; figos-lint: allow)
        if (P->days == 30) day_bar(f, a, P->sel, th->tertiary);
        else { const float y = y_of((lo + hi) / 2); fig_circle(f, x, y, 11, th->onPrimary, a); fig_circle(f, x, y, 8, th->onSurface, a); }
    } else {
        if (isnan(P->now)) snprintf(s, sizeof s, "%s", TR("Not heard now")); else hist_words(P->what, P->now, s, sizeof s);
        if (P->any) range_words(P->what, P->least, P->most, u, sizeof u);
    }
    fig_text_c(P->sel < 0 && isnan(P->now) ? &FIG_TYPE_TITLE_MEDIUM : &FIG_TYPE_TITLE_LARGE, s, f, FIG_REF_C, WORDS_Y, th->onSurface, a);
    if (u[0]) fig_text_c(&FIG_TYPE_BODY_MEDIUM, u, f, FIG_REF_C, UNDER_Y, th->onSurfaceVariant, a);
}
static int boxes(int b[][4], int max)
{
    if (!P || max < 2) return 0;
    const int words[4] = { 50, (int)WORDS_Y - 4, 416, (int)UNDER_Y + 40 };
    memcpy(b[0], words, sizeof words);
    if (P->sel < 0) return 1;
    const int x = (int)roundf(col_x(P->sel)), at[4] = { x - 13, (int)TOP - 13, x + 13, (int)BASE + 13 };
    memcpy(b[1], at, sizeof at);
    return 2;
}
static bool on_curve(float x, float y) { return P && P->any && x > X0 - 20 && x < X1 + 20 && y > TOP - 24 && y < BASE + 24; }
static void press(float x, float y, bool d)
{
    if (!P) return;
    if (d) { P->in = on_curve(x, y); if (P->in) { P->held = true; P->x = x; } return; }
    if (P->held) { P->held = false; P->till = fig_now() + SHOWN_S; }
}
static void tap(float x, float y) { (void)x; (void)y; }        // (the press has read it already)
static bool drag(int phase, int axis, float dx, float dy, float v)
{
    (void)axis; (void)dy; (void)v;
    if (!P) return false;
    if (phase == FIG_DRAG_BEGIN) { if (!P->in) return false; P->held = true; P->x0 = P->x; }
    if (!P->held) return false;
    P->x = fminf(fmaxf(P->x0 + dx, X0), X1 - 1);
    if (phase == FIG_DRAG_END) { P->held = false; P->till = fig_now() + SHOWN_S; }
    return true;
}
static const char *edge(int *icon, bool *tonal)
{
    (void)icon; *tonal = true;
    const int w = P ? next_what() : 0;
    return w ? what_name(w) : NULL;
}
static void edge_tap(void)
{
    const int w = P ? next_what() : 0;
    if (!w) return;
    P->what = (uint16_t)w; P->sel = -1; load();
}
const fig_screen_t FIG_SCREEN_HISTORY = { .name = "history", .app = &HUB_APP, .time = true, .top_bar = bar, .enter = enter, .step = step, .draw = draw, .draw_moving = moving,
                                          .moving_boxes = boxes, .press = press, .tap = tap, .drag = drag, .swipe_claim = on_curve, .edge_action = edge, .edge_tap = edge_tap };
void hub_history(const char *id)
{
    const int w = whats_of(fig_thing(id));
    if (!w || (!P && !(P = heap_caps_calloc(1, sizeof *P, MALLOC_CAP_SPIRAM)))) return;
    snprintf(P->id, sizeof P->id, "%s", id);
    P->what = 0;
    for (int i = NWHAT - 1; i >= 0; i--) if (w & WHATS[i]) P->what = WHATS[i];
    P->days = 1;
    fig_nav_push(&FIG_SCREEN_HISTORY, FIG_ENTER_PUSH);
}
bool hub_history_line(const fig_thing_t *t, char *out, int n)
{
    const int w = whats_of(t);
    float lo, hi;
    if (!w) return false;
    snprintf(out, n, "%s", !hist_days() || !hist_kept(t->id) ? TR("Not kept") : TR("Nothing yet"));
    for (int i = 0; i < NWHAT; i++) if (w & WHATS[i] && hist_range(t, WHATS[i], &lo, &hi)) {
        char r[40];
        range_words(WHATS[i], lo, hi, r, sizeof r);
        snprintf(out, n, TR("%s in 24 h"), r);
        break;
    }
    return true;
}

// ----- Settings › History: how long, of which devices, and Erase -----

enum { T_DAYS = 1, T_THING = 10 };
static const int KEEP[] = { 0, 1, 7, 30 };
static hub_rows_t *R;
static uint32_t rVer, rThings;
static void set_build(bool keep)
{
    int n = 0;
    char b[60];
    for (int i = 0; i < fig_things_count(); i++) n += whats_of(fig_things_at(i)) != 0;
    if (!hub_rows_grow(&R, 9 + n)) return;
    rVer = hist_version(); rThings = fig_things_version();
    hub_rows_begin(R, TR("History"));
    for (int i = 0; i < 4; i++) {
        const bool on = hist_days() == KEEP[i];
        fig_button_t *k = &R->r[hub_row(R, HUB_BUTTON, T_DAYS + i, -1, KEEP[i] ? period_name(KEEP[i]) : TR("Off"), NULL)].b;
        k->kind = on ? FIG_BTN_TONAL : FIG_BTN_CONTAINER;
        k->trailing = on ? FIG_TRAIL_RADIO_ON : FIG_TRAIL_RADIO_OFF;
    }
    if (hist_full()) hub_row(R, HUB_NOTE, -1, -1, NULL, TR("There is no room for more: keep fewer devices or fewer days."));
    if (n && hist_days()) {
        hub_row(R, HUB_SUB, -1, -1, TR("Devices"), NULL);
        for (int i = 0; i < fig_things_count(); i++) {
            const fig_thing_t *t = fig_things_at(i);
            const int w = whats_of(t);
            if (!w) continue;
            b[0] = 0;
            for (int k = 0; k < NWHAT; k++) if (w & WHATS[k]) { const int l = (int)strlen(b); snprintf(b + l, sizeof b - (size_t)l, "%s%s", l ? ", " : "", what_name(WHATS[k])); }
            R->r[hub_row(R, HUB_BUTTON, T_THING + i, fig_thing_icon(t), t->name, b)].b.trailing = hist_kept(t->id) ? FIG_TRAIL_SWITCH_ON : FIG_TRAIL_SWITCH_OFF;
        }
    } else if (!n) hub_row(R, HUB_NOTE, -1, -1, NULL, TR("No device measures anything yet."));
    if (hist_used() > 0) fig_list_footer(&R->L, -1, TRC("history", "Erase"), true);
    hub_rows_end(R, keep);
}
static void set_enter(void) { set_build(false); }
static void set_step(float dt)
{
    if (!R) return;
    if (rVer != hist_version() || rThings != fig_things_version()) set_build(true);
    fig_list_step(&R->L, dt);
}
static void set_draw(const fig_xf_t *f, float a) { if (R) fig_list_draw(&R->L, f, a); }
static void set_press(float x, float y, bool d) { if (R) fig_list_press(&R->L, x, y, d); }
static bool set_drag(int p, int axis, float dx, float dy, float v) { (void)dx; (void)v; return R && fig_list_drag(&R->L, p, axis, dy); }
static void erase_yes(void *ctx) { (void)ctx; hist_erase(); fig_confirm_show(true, TR("Erased"), &HUB_APP); }
static void set_tap(float x, float y)
{
    const int k = hub_rows_hit(R, x, y);
    if (k != HUB_FOOTER && k < 1) return;
    fig_sfx(FIG_SFX_CLICK);
    if (k == HUB_FOOTER) fig_alert_open(&(fig_alert_t){ .app = &HUB_APP, .icon = FIG_ICON_CLOSE, .title = TR("Erase the history?"), .text = TR("What every device measured until now. It can\xE2\x80\x99t be undone."), .on_confirm = erase_yes });
    else if (k < T_THING) hist_days_set(KEEP[k - T_DAYS]);
    else if (k - T_THING < fig_things_count()) { const char *id = fig_things_at(k - T_THING)->id; hist_keep(id, !hist_kept(id)); }
}
const fig_screen_t FIG_SCREEN_HISTORY_SET = { .name = "history-set", .app = &HUB_APP, .time = true, .enter = set_enter, .step = set_step, .draw = set_draw, .press = set_press, .tap = set_tap, .drag = set_drag };
void hist_line(char *out, int n) { snprintf(out, n, "%s", hist_days() ? period_name(hist_days()) : TR("Off")); }

void hub_history_frame(void)
{
    hub_rows_sweep(&R, &FIG_SCREEN_HISTORY_SET);
    if (!P || fig_nav_has(&FIG_SCREEN_HISTORY) || fig_nav_moving()) return;
    heap_caps_free(P); P = NULL;
}
