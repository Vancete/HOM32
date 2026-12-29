// The panel (hub.h): the devices as cards, right of the watch face, as the web page shows them (link.h). A page is a room's
// next four, those in no room last; the room's name is beside the time and the pages' dots along the bottom (home.c, whose
// pager they are pages of). A card is its icon and name, the main thing it says, the rest under it, and the last 24 hours of
// what it measures as a line. A tap and a hold do what they do in the list of devices (hub_tap; a hold: its page).
//
// A page is always full: four cards are two rows of two, three have a wide one under them, two are wide, one is the page.
#include "hub.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "esp_heap_caps.h"
#include "history.h"
#include "sem.h"

#define EACH 4                               // cards a page, at most
#define X0 12.0f                             // the page's box, inside the glass's corners and over the dots
#define X1 (FIG_REF_W - X0)
#define Y0 60.0f
#define Y1 440.0f
#define GAP 10.0f
#define CELL_LOW 15                          // % (hub.c tells of it from there down)

typedef struct { int first, n; } page_t;     // of fig_things_at, which has them by room
typedef struct { float x, y, w, h; } box_t;

static struct { char id[24]; double at; } hold;                // a finger on a card: whose, since when
static bool pressedAdd;

/// The pages there are; *o: the one asked for.
static int pages(int want, page_t *o)
{
    const int things = fig_things_count();
    int p = 0;
    for (int i = 0; i < things; p++) {
        int n = 1;
        while (n < EACH && i + n < things && !strcmp(fig_things_at(i + n)->room, fig_things_at(i)->room)) n++;
        if (p == want) *o = (page_t){ i, n };
        i += n;
    }
    return p;
}
int hub_panel_pages(void)
{
    if (!FIG_GLASS_CORNER) return 0;                           // (a round glass has no room for four)
    const int n = pages(-1, NULL);
    return n ? n : fig_things_can_join();                      // (none yet: a page that says so)
}
const char *hub_panel_room(int page)
{
    page_t p = { 0, 0 };
    pages(page, &p);
    return p.n ? fig_things_at(p.first)->room : "";
}
static box_t box_of(int n, int k)
{
    const float w = (X1 - X0 - GAP) / 2, h = (Y1 - Y0 - GAP) / 2;
    if (n == 1) return (box_t){ X0, Y0, X1 - X0, Y1 - Y0 };
    if (n == 2) return (box_t){ X0, Y0 + k * (h + GAP), X1 - X0, h };
    return (box_t){ X0 + k % 2 * (w + GAP), Y0 + k / 2 * (h + GAP), n == 3 && k == 2 ? X1 - X0 : w, h };
}
static const fig_thing_t *thing_at(int page, float x, float y)
{
    page_t p = { 0, 0 };
    pages(page, &p);
    for (int k = 0; k < p.n; k++) {
        const box_t b = box_of(p.n, k);
        if (x >= b.x && x < b.x + b.w && y >= b.y && y < b.y + b.h) return fig_things_at(p.first + k);
    }
    return NULL;
}

// ===== what a card says =====

typedef struct { char what[32], more[48], brief[16]; bool number; } say_t;         // brief: .more where there's less room
static void add(char *to, size_t n, const char *s)
{
    const size_t at = strlen(to);
    snprintf(to + at, n - at, "%s%s", at ? " \xC2\xB7 " : "", s);
}
static void say(const fig_thing_t *t, say_t *o)
{
    const int pct = (int)lroundf((t->kind == FIG_THING_BLINDS ? t->position : t->level) * 100);
    char b[32];
    const char *w = NULL;
    *o = (say_t){ 0 };
    switch (t->kind) {
    case FIG_THING_CLIMATE: case FIG_THING_THERMOSTAT:
        if (t->has & FIG_THING_TEMPERATURE) { hist_words(FIG_THING_TEMPERATURE, t->temperature, o->what, sizeof o->what); o->number = true; }
        if (t->has & FIG_THING_HUMIDITY) {
            hist_words(FIG_THING_HUMIDITY, t->humidity, b, sizeof b);
            if (o->number) { snprintf(o->more, sizeof o->more, TR("%d %% humidity"), (int)lroundf(t->humidity)); snprintf(o->brief, sizeof o->brief, "%.15s", b); }
            else { snprintf(o->what, sizeof o->what, "%s", b); o->number = true; }
        }
        if (t->has & FIG_THING_TARGET) { snprintf(b, sizeof b, TR("Set to %.1f\xC2\xB0"), t->target); if (o->what[0]) add(o->more, sizeof o->more, b); else snprintf(o->what, sizeof o->what, "%s", b); }
        break;
    case FIG_THING_LIGHT: case FIG_THING_PLUG:
        if (t->has & FIG_THING_ON) w = t->kind == FIG_THING_LIGHT ? t->on ? TRC("light", "On") : TRC("light", "Off") : t->on ? TR("On") : TR("Off");
        if (t->on && t->has & FIG_THING_LEVEL) { snprintf(b, sizeof b, TR("Brightness %d %%"), pct < 1 ? 1 : pct); add(o->more, sizeof o->more, b); }
        break;
    case FIG_THING_BLINDS:
        if (!(t->has & FIG_THING_POSITION)) break;
        if (pct > 0 && pct < 100) snprintf(o->what, sizeof o->what, TR("%d %% open"), pct); else w = pct ? TR("Open") : TR("Closed");
        break;
    case FIG_THING_DOOR: if (t->has & FIG_THING_ACTIVE) w = t->active ? TR("Open") : TR("Closed"); break;
    case FIG_THING_MOTION: if (t->has & FIG_THING_ACTIVE) w = t->active ? TR("Motion") : TR("No motion"); break;
    case FIG_THING_LEAK: if (t->has & FIG_THING_ACTIVE) w = t->active ? TR("Water found") : TR("Dry"); break;
    case FIG_THING_SMOKE: if (t->has & FIG_THING_ACTIVE) w = t->active ? TR("Smoke found") : TR("No smoke"); break;
    default: w = TR("In the network");
    }
    if (w) snprintf(o->what, sizeof o->what, "%s", w);
    static const uint16_t REST[] = { FIG_THING_POWER, FIG_THING_TEMPERATURE, FIG_THING_HUMIDITY };
    for (int i = 0; i < 3; i++) {                              // what else it measures
        if (!(t->has & REST[i]) || (i && (t->kind == FIG_THING_CLIMATE || t->kind == FIG_THING_THERMOSTAT))) continue;
        hist_words(REST[i], i == 0 ? t->power : i == 1 ? t->temperature : t->humidity, b, sizeof b);
        add(o->more, sizeof o->more, b);
    }
    if (!t->reachable) {                                       // (under it, the last it said)
        snprintf(o->more, sizeof o->more, "%s", o->what);
        snprintf(o->what, sizeof o->what, "%s", TR("Not answering"));
        o->brief[0] = 0; o->number = false;
    } else if (!o->what[0]) snprintf(o->what, sizeof o->what, "%s", TR("Nothing heard yet"));
}

// ===== the last 24 hours, as a line =====

#define POINTS 36                            // a day of them, forty minutes each
#define PER (HIST_DAY / POINTS)
#define NONE 255
typedef struct { uint32_t who, ver, slot; bool any; uint8_t y[POINTS]; } line_t;    // y: 0 its lowest … 254 its highest
static line_t *lines;                        // of the page that shows and those beside it: [page % 3 × EACH + card]
static const uint16_t WHATS[] = { FIG_THING_TEMPERATURE, FIG_THING_POWER, FIG_THING_HUMIDITY };

/// What of it the line is of, as on the web page; 0: nothing of it is kept.
static int line_what(const fig_thing_t *t)
{
    for (int i = 0; i < 3; i++) if (hist_any(t->id, WHATS[i])) return WHATS[i];
    return 0;
}
static uint32_t who_is(const fig_thing_t *t)
{
    uint32_t h = 2166136261u;
    for (const char *s = t->id; *s; s++) h = (h ^ (uint8_t)*s) * 16777619u;
    return h | 1;
}
static uint32_t slot_now(void) { return (uint32_t)(time(NULL) / HIST_SLOT_S); }
static const line_t *line_of(int page, int k, const fig_thing_t *t)
{
    const line_t *l = lines ? &lines[page % 3 * EACH + k] : NULL;
    return l && l->any && l->who == who_is(t) ? l : NULL;
}
static void line_load(line_t *l, const fig_thing_t *t)
{
    const int what = line_what(t);
    int16_t v[HIST_DAY];
    float y[POINTS], lo = 1e9f, hi = -1e9f;
    int some = 0;
    uint32_t last = 0;
    *l = (line_t){ .who = who_is(t), .ver = hist_version(), .slot = slot_now() };
    if (!what || !hist_day(t->id, what, v, &last)) return;
    const uint32_t late = l->slot > last ? l->slot - last : 0;
    if (late >= HIST_DAY) return;
    for (int i = 0; i < POINTS; i++) {
        float sum = 0;
        int n = 0;
        for (int j = i * PER + (int)late; j < (i + 1) * PER + (int)late && j < HIST_DAY; j++) if (v[j] != HIST_NONE) { sum += hist_value(what, v[j]); n++; }
        y[i] = n ? sum / n : NAN;
        if (n) { some++; lo = fminf(lo, y[i]); hi = fmaxf(hi, y[i]); }
    }
    if (some < 2) return;                                      // (one point is no line yet)
    const float room = what == FIG_THING_TEMPERATURE ? 1 : 4, mid = (lo + hi) / 2, half = fmaxf(hi - lo, room) / 2;    // (a tenth of a degree isn't a peak)
    for (int i = 0; i < POINTS; i++) l->y[i] = isnan(y[i]) ? NONE : (uint8_t)lroundf(127 + (y[i] - mid) / half * 127);
    l->any = true;
}
/// One a frame, those that show first: each is read from flash.
static void lines_step(float at)
{
    const int near = (int)lroundf(at);
    for (int d = 0; d < 3; d++) {
        const int page = d == 0 ? near : d == 1 ? near + 1 : near - 1;
        page_t p = { 0, 0 };
        if (page < 0 || page >= pages(page, &p)) continue;
        for (int k = 0; k < p.n; k++) {
            const fig_thing_t *t = fig_things_at(p.first + k);
            if (!lines && !(lines = heap_caps_calloc(3 * EACH, sizeof *lines, MALLOC_CAP_SPIRAM))) return;
            line_t *l = &lines[page % 3 * EACH + k];
            if (l->who == who_is(t) && l->ver == hist_version() && l->slot == slot_now()) continue;
            line_load(l, t);
            return;
        }
    }
}
static void line_draw(const line_t *l, const fig_xf_t *f, float a, box_t b, fig_color_t c)
{
    float xy[2 * POINTS];
    const float w = FIG_STROKE_MARK;
    for (int i = 0; i < POINTS; i++) {
        int n = 0;
        float x = 0, y = 0;
        for (; i < POINTS && l->y[i] != NONE; i++, n++) {
            x = b.x + w / 2 + i * (b.w - w) / (POINTS - 1); y = b.y + b.h - w / 2 - l->y[i] * (b.h - w) / 254;
            xy[2 * n] = FIG_X(f, x); xy[2 * n + 1] = FIG_Y(f, y);
        }
        if (n > 1) fig_gfx_polyline(xy, n, w * f->k, c, a);      // (through f; figos-lint: allow)
        else if (n) fig_circle(f, x, y, w / 2, c, a);
    }
}

// ===== the cards =====

static void words(const fig_text_style_t *st, const char *s, const fig_xf_t *f, float x, float y, float w, fig_color_t c, float a)
{
    const fig_text_layer_t *l = fig_text_layer(st, s, w, 1, FIG_TEXT_LEFT);
    if (l) fig_layer(l, f, x, y, c, a);
}
static void card(const fig_thing_t *t, const line_t *l, box_t b, const fig_xf_t *f, float a)
{
    static const fig_text_style_t *const SAID[] = { &FIG_TYPE_TITLE_LARGE, &FIG_TYPE_TITLE_MEDIUM, &FIG_TYPE_TITLE_SMALL };
    const fig_theme_t *th = fig_theme();
    const bool page = b.h > 300, wide = !page && b.w > 300;
    const bool loud = t->reachable && t->active && (t->kind == FIG_THING_LEAK || t->kind == FIG_THING_SMOKE);
    const bool lit = !loud && t->reachable && (t->active || (t->kind <= FIG_THING_LIGHT && t->on));
    const fig_color_t bg = loud ? th->errorContainer : lit ? th->primaryContainer : th->surfaceContainer;
    const fig_color_t ink = loud ? th->onErrorContainer : lit ? th->onPrimaryContainer : th->onSurface;
    const fig_color_t soft = loud || lit ? ink : th->onSurfaceVariant;
    const float pad = page ? FIG_SPACE_L : FIG_SPACE_M, x = b.x + pad, in = b.w - 2 * pad;
    float y = b.y + pad;
    say_t s;
    say(t, &s);
    FIG_SEM(if (a > 0.5f) host_sem_target(t->name, FIG_X(f, b.x), FIG_Y(f, b.y), FIG_X(f, b.x + b.w), FIG_Y(f, b.y + b.h)));
    fig_rrect(f, b.x, b.y, b.w, b.h, page ? FIG_RADIUS_L : FIG_RADIUS_M, bg, a);
    if (hold.id[0] && !strcmp(hold.id, t->id)) fig_rrect(f, b.x, b.y, b.w, b.h, page ? FIG_RADIUS_L : FIG_RADIUS_M, ink, a * FIG_STATE_PRESSED);
    // its icon and name
    const fig_text_style_t *const name = page ? &FIG_TYPE_TITLE_MEDIUM : &FIG_TYPE_BODY_EXTRA_SMALL_PROMINENT;
    const float icon = page ? FIG_ICON_SIZE_M : FIG_ICON_SIZE_S, nx = icon + FIG_SPACE_XS;
    fig_icon(f, fig_thing_icon(t), x + icon / 2, y + name->line / 2, icon, soft, a);
    words(name, t->name, f, x + nx, y, in - nx, soft, a);
    y += name->line + (page ? FIG_SPACE_S : FIG_SPACE_XXS);
    // the main thing it says: a number as large as it goes, words as they fit
    const float col = wide && l ? 200 : in, tall = page ? FIG_TYPE_DISPLAY_LARGE.line : FIG_TYPE_DISPLAY_SMALL.line;
    const fig_text_style_t *const st = s.number ? page ? &FIG_TYPE_DISPLAY_LARGE : &FIG_TYPE_DISPLAY_SMALL : fig_text_fit(SAID, 3, s.what, col, tall, 0, 0);
    const fig_text_layer_t *const said = fig_text_layer(st, s.what, col, 2, FIG_TEXT_LEFT);     // (two lines when they need them)
    if (said) { fig_layer(said, f, x, y + fmaxf(tall - said->box_h, 0) / 2, t->reachable ? ink : soft, a); y += fmaxf(tall, said->box_h); }
    // the rest, and a battery that runs low
    const fig_text_style_t *const small = page ? &FIG_TYPE_BODY_LARGE : &FIG_TYPE_BODY_EXTRA_SMALL;
    float room = col;
    if (t->has & FIG_THING_BATTERY && t->battery <= CELL_LOW) {
        char n[8];
        hist_words(FIG_THING_HUMIDITY, t->battery, n, sizeof n);         // ("9 %")
        const float w = fig_text_width(small, n), at = x + col - w;
        const fig_color_t c = loud || lit ? ink : th->warning;
        fig_text(small, n, f, at, y, c, a);
        fig_icon(f, FIG_ICON_BATTERY, at - FIG_ICON_SIZE_S / 2, y + small->line / 2, FIG_ICON_SIZE_S, c, a);
        room -= w + FIG_ICON_SIZE_S + FIG_SPACE_XS;
    }
    const char *more = s.brief[0] && fig_text_width(small, s.more) > room ? s.brief : s.more;
    if (more[0]) words(small, more, f, x, y, room, soft, a * (loud || lit ? 0.8f : 1));
    y += small->line;
    if (!l) return;
    const float foot = b.y + b.h - pad;
    const box_t at = page ? (box_t){ x, y + FIG_SPACE_L, in, foot - y - FIG_SPACE_L } : wide ? (box_t){ x + col + FIG_SPACE_L, b.y + pad + name->line + FIG_SPACE_M, in - col - FIG_SPACE_L, foot - b.y - pad - name->line - FIG_SPACE_M - FIG_SPACE_XS }
                          : (box_t){ x, y + FIG_SPACE_XS, in, foot - y - FIG_SPACE_XS };
    line_draw(l, f, a, at, loud || lit ? ink : th->primary);
}
void hub_panel_draw(int page, const fig_xf_t *f, float a)
{
    const fig_theme_t *th = fig_theme();
    page_t p = { 0, 0 };
    if (!pages(page, &p)) {
        fig_icon(f, FIG_ICON_HOME, FIG_REF_C, 178, FIG_ICON_SIZE_XL, th->onSurfaceVariant, a);
        fig_text_c(&FIG_TYPE_BODY_LARGE, TR("No devices yet"), f, FIG_REF_C, 226, th->onSurfaceVariant, a);
        fig_edge_button(f, a, FIG_EDGE_ACTION_H, FIG_ICON_ADD, TR("Add device"), false, pressedAdd);
        return;
    }
    for (int k = 0; k < p.n; k++) { const fig_thing_t *t = fig_things_at(p.first + k); card(t, line_of(page, k, t), box_of(p.n, k), f, a); }
}

// ===== the finger =====

void hub_panel_step(float at, bool still)
{
    lines_step(at);
    if (hold.id[0] && still && fig_now() - hold.at >= 0.5) {
        fig_sfx(FIG_SFX_CLICK);
        char id[24];
        memcpy(id, hold.id, sizeof id);
        hold.id[0] = 0;
        hub_device(id);
    }
}
void hub_panel_press(int page, float x, float y, bool down)
{
    const fig_thing_t *t = down ? thing_at(page, x, y) : NULL;
    snprintf(hold.id, sizeof hold.id, "%s", t ? t->id : "");
    hold.at = fig_now();
    pressedAdd = down && !fig_things_count() && fig_edge_button_hit(FIG_EDGE_ACTION_H, x, y);
}
void hub_panel_tap(int page, float x, float y)
{
    const fig_thing_t *t = thing_at(page, x, y);
    if (t) hub_tap(t);
    else if (!fig_things_count() && fig_edge_button_hit(FIG_EDGE_ACTION_H, x, y)) { fig_sfx(FIG_SFX_CLICK); fig_nav_push(&FIG_SCREEN_PAIR, FIG_ENTER_PUSH); }
}
