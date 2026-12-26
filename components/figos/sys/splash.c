// The first seconds after a start: HOM32 in the middle of the glass and a ring turning round it, while Wi-Fi joins and brings
// the time, so that the clock doesn't come up with none. It goes by itself as soon as there is nothing left to wait for, and
// after MOST seconds whatever happens; a tap or any button goes past it. It lies over the watch face, which it uncovers.
// Not in safe mode nor while a reset runs, which have a root of their own.
#include <stdio.h>
#include <stdlib.h>

#include "fig_clock.h"
#include "fig_device.h"
#include "fig_os.h"
#include "fig_loading.h"
#include "figos.h"
#include "net.h"
#include "settings.h"

#define LEAST 2.2f                       // it stays this long, s: long enough to be read
#define MOST 10.0f                       // Wi-Fi and the time take 7 s beside Zigbee (measured)
#define RING_R 132.0f

extern const fig_screen_t FIG_SCREEN_SPLASH;
static double since;                     // 0: it isn't up
static bool tourNext;

/// Nothing more to wait for: the time has come, or there is no network it could come by.
static bool ready(const net_status_t *st)
{
    if (st->state == NET_NONE || st->state == NET_WAITING) return true;
    return st->state == NET_UP && fig__clock_source() == FIG_CLOCK_WIFI && !fig__clock_kept();
}
static const char *words(void)
{
    net_status_t st;
    net_status(&st);
    return ready(&st) ? TR("Starting") : st.state == NET_UP ? TR("Getting the time") : TR("Joining Wi-Fi");
}
static void step(float dt)
{
    (void)dt;
    const float t = (float)(fig_now() - since);
    net_status_t st;
    net_status(&st);
    if (fig_nav_showing(&FIG_SCREEN_SPLASH) && (t > MOST || (t > LEAST && ready(&st)))) fig_nav_home();
}
static void draw(const fig_xf_t *f, float a)
{
    const fig_theme_t *th = fig_theme();
    fig_text_mid(&FIG_TYPE_DISPLAY_MEDIUM, "HOM32", f, FIG_REF_C, FIG_REF_C, th->onBackground, a);
    fig_text_mid(&FIG_TYPE_BODY_MEDIUM, words(), f, FIG_REF_C, 408, th->onSurfaceVariant, a);
}
static void ring(const fig_xf_t *f, float a) { fig_loading_ring(f, a, FIG_REF_C, FIG_REF_C, RING_R); }
static bool ring_box(int b[4]) { return fig_loading_ring_box(FIG_REF_C, FIG_REF_C, RING_R, b); }
static void tap(float x, float y) { (void)x; (void)y; fig_nav_home(); }
const fig_screen_t FIG_SCREEN_SPLASH = { .name = "splash", .step = step, .draw = draw, .draw_moving = ring, .moving_box = ring_box, .tap = tap };

/// At boot, once the watch face is there: over it, and the gesture tour after it when it is still to be given.
void fig__splash_start(bool tour)
{
    char v[4];
    bool on = true;
#ifdef HOST
    extern int host_realtime;                               // (the harness's scenarios begin on the face, but for those that ask)
    on = host_realtime;
#endif
    if (settings_get("splash", v, sizeof v)) on = atoi(v);
    if (!on) { if (tour) fig_tour_start(); return; }
    tourNext = tour;
    since = fig_now();
    fig_nav_jump(&FIG_SCREEN_SPLASH);
}
/// Each frame: what comes after it, however it was left.
void fig__splash_frame(void)
{
    if (!since || fig_nav_has(&FIG_SCREEN_SPLASH)) return;
    since = 0;
    if (tourNext) { tourNext = false; fig_tour_start(); }
}
