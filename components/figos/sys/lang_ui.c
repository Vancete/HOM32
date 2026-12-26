// Settings › Language: a row for each, by its own name, so it can be found again from a language one doesn't read. A tap
// changes every word there and then. And the console's `lang en|es`.
#include <stdio.h>

#include "fig_os.h"
#include "figos.h"
#include "../hub/hub.h"
#include "lang.h"

static hub_rows_t *R;
extern const fig_screen_t FIG_SCREEN_LANGUAGE;

static void build(bool keep)
{
    if (!hub_rows_grow(&R, 1 + FIG_LANGS)) return;
    hub_rows_begin(R, TR("Language"));
    for (int i = 0; i < FIG_LANGS; i++) {
        const bool on = i == fig_lang();
        fig_button_t *k = &R->r[hub_row(R, HUB_BUTTON, i, -1, fig_lang_name(i), NULL)].b;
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
    fig_lang_set(k);
}
const fig_screen_t FIG_SCREEN_LANGUAGE = { .name = "language", .time = true, .enter = enter, .step = step, .draw = draw,
                                           .press = press, .tap = tap, .drag = drag };

static volatile int want;                    // the console's (another task), done on the frame loop: a language + 1
static void cmd_lang(const char *a, const char *b)
{
    (void)b;
    const int l = fig__lang_of(a);
    if (a && l < 0) { printf("@ERR lang en|es\n"); return; }
    if (a) want = l + 1;
    printf("@OK lang %s\n", fig_lang_name(a ? l : fig_lang()));
}
void fig__lang_frame(void)
{
    static bool init;
    if (!init) { init = true; fig_console_add("lang", cmd_lang); }
    if (want) { fig_lang_set(want - 1); want = 0; }
    hub_rows_sweep(&R, &FIG_SCREEN_LANGUAGE);
}
