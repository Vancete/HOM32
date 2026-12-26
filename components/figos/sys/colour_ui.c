// Settings › Display › Colour: the one colour of what is on, chosen or the thing to press, on every screen (the hub's too:
// HUB_APP takes the system's seed). A row for each, with a disc of what it gives; a tap colours everything there and then.
#include <stdio.h>

#include "fig_device.h"
#include "fig_os.h"
#include "figos.h"
#include "settings.h"
#include "../hub/hub.h"

static const struct { uint32_t seed; const char *name; } COLOURS[] = {      // (each with its scheme in core/theme.c and its face in sys/face.c)
    { 0x8858F8, TRN("Lavender") }, { 0x9BC2E5, TRN("Blue") }, { 0x4CAF50, TRN("Green") },
    { 0xF3AE07, TRN("Cream") }, { 0xD97757, TRN("Peach") }, { 0xF06292, TRN("Pink") },
};
#define N (int)(sizeof COLOURS / sizeof COLOURS[0])
static uint32_t seed = 0x8858F8;
uint32_t fig_system_seed(void) { return seed; }

void fig__colour_init(void)
{
    char b[16];
    unsigned v;
    if (settings_get("seed", b, sizeof b) && sscanf(b, "%x", &v) == 1) seed = v;
}
static int chosen(void)
{
    for (int i = 0; i < N; i++) if (COLOURS[i].seed == seed) return i;
    return -1;
}
const char *fig__colour_name(void) { const int i = chosen(); return i < 0 ? NULL : TR(COLOURS[i].name); }

void fig__colour_disc(const fig_xf_t *f, float a, float cx, float cy, float size, void *ctx)
{
    fig_circle(f, cx, cy, size * 0.36f, fig_theme_primary(ctx ? *(const uint32_t *)ctx : seed), a);
}

static hub_rows_t *R;
extern const fig_screen_t FIG_SCREEN_COLOUR;

static void build(bool keep)
{
    if (!hub_rows_grow(&R, 1 + N)) return;
    hub_rows_begin(R, TR("Colour"));
    for (int i = 0; i < N; i++) {
        const bool on = i == chosen();
        fig_button_t *k = &R->r[hub_row(R, HUB_BUTTON, i, -1, TR(COLOURS[i].name), NULL)].b;
        k->draw_avatar = fig__colour_disc;
        k->ctx = (void *)&COLOURS[i].seed;
        k->kind = on ? FIG_BTN_TONAL : FIG_BTN_CONTAINER;
        k->trailing = on ? FIG_TRAIL_RADIO_ON : FIG_TRAIL_RADIO_OFF;
    }
    hub_rows_end(R, keep);
}
static void enter(void) { build(false); }
static void step(float dt)
{
    static uint32_t seen;
    if (!R || seen != fig_lang_version()) { seen = fig_lang_version(); build(true); }
    if (R) fig_list_step(&R->L, dt);
}
static void draw(const fig_xf_t *f, float a) { if (R) fig_list_draw(&R->L, f, a); }
static void press(float x, float y, bool down) { if (R) fig_list_press(&R->L, x, y, down); }
static bool drag(int p, int axis, float dx, float dy, float v) { (void)dx; (void)v; return R && fig_list_drag(&R->L, p, axis, dy); }
static void tap(float x, float y)
{
    const int k = hub_rows_hit(R, x, y);
    if (k < 0) return;
    fig_sfx(FIG_SFX_CLICK);
    if (COLOURS[k].seed == seed) return;
    char b[12];
    seed = COLOURS[k].seed;
    snprintf(b, sizeof b, "%06x", (unsigned)seed);
    settings_set("seed", b);
    build(true);
}
const fig_screen_t FIG_SCREEN_COLOUR = { .name = "colour", .time = true, .enter = enter, .step = step, .draw = draw,
                                         .press = press, .tap = tap, .drag = drag };
void fig__colour_sweep(void) { hub_rows_sweep(&R, &FIG_SCREEN_COLOUR); }
