// The system's Settings (the prototype's SCREENS.settings, wifi, volume, brightness, battery, about; sheet 25–30): a
// list of the device's settings, each opening its own screen.
#include "fig_os.h"
#include "fig_hw.h"
#include "board.h"
#include "fig_version.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "fig_list.h"
#include "net.h"
#include "fig_device.h"
#include "fig_home.h"
#include "figos.h"
#include "widgets.h"
#include "../hub/history.h"
#include "../hub/link.h"
#include "../hub/hub.h"
#include "../hub/weather.h"
#include "../hub/zigbee.h"
#include "buttons.h"
#include "tall.h"

#define C 233.0f
#define PI_F FIG_PI
static inline float clamp01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }

// ----- the device -----

static int volume = 7, volumeBefore = 7;

void fig_device_apply(void)
{
    char b[8];
    if (settings_get("vol", b, sizeof b)) volume = atoi(b);
    if (volume < 0 || volume > 10) volume = 7;
    audio_volume(volume * 10);
    fig__brightness_init();
}
int fig_volume(void) { return volume; }
void fig_volume_set(int v)
{
    char b[8];
    volume = v < 0 ? 0 : v > 10 ? 10 : v;
    audio_volume(volume * 10);
    snprintf(b, sizeof b, "%d", volume);
    settings_set("vol", b);
}
void fig_mute_toggle(void)
{
    if (volume) { volumeBefore = volume; fig_volume_set(0); }
    else fig_volume_set(volumeBefore ? volumeBefore : 7);
}
void fig_volume_preview(int v) { volume = v < 0 ? 0 : v > 10 ? 10 : v; audio_volume(volume * 10); }

// ----- the sliders (ui/pill.c): each page's pill and the row's, in PSRAM; the values are the device's, in stops -----

#define BRIGHT_STOPS 8
#define VOL_STOPS 11
static const float VOL_AT[VOL_STOPS] = { 0, 0.1f, 0.2f, 0.3f, 0.4f, 0.5f, 0.6f, 0.7f, 0.8f, 0.9f, 1 };
static const float BRIGHT_AT[BRIGHT_STOPS] = { 0.125f, 0.25f, 0.375f, 0.5f, 0.625f, 0.75f, 0.875f, 1 };
static struct { fig_pill_t vol, bright, row; float volV, brightV, rowV; fig_xf_t rowF; float rowA; bool rowShown; } *Pl;

static void pills_alloc(void) { if (!Pl) Pl = heap_caps_calloc(1, sizeof *Pl, MALLOC_CAP_SPIRAM); }
/// Where the row draws: through its item's transform, shrunk about its middle so its ends stay inside the glass as it
/// scrolls toward the edge (a list re-outlines its buttons' corners; a capsule keeps its shape).
static void pill_row_at(const fig_xf_t *f, float a)
{
    if (!Pl) return;
    const float R = 227, hw = 207, hh = 52;
    float cy = FIG_Y(f, hh), dy = fabsf(cy - C), cr = hh * f->k, q = (R - cr) * (R - cr) - dy * dy;
    float half = q > 0 ? sqrtf(q) + cr : cr, m = half / (hw * f->k);
    if (m > 1) m = 1;
    Pl->rowF = (fig_xf_t){ f->k * m, f->tx + (hw - C) * f->k * (1 - m), f->ty + (hh - C) * f->k * (1 - m) };
    Pl->rowA = a; Pl->rowShown = true;
}

// ----- a list of buttons (Settings, Wi-Fi) -----

#define MAXROWS 17
typedef struct { fig_list_t L; fig_button_t b[MAXROWS]; char sub[MAXROWS][48]; const char *head; int kind[MAXROWS]; } rows_t;

static void rows_item(fig_list_t *L, int i, const fig_xf_t *f, float a, float w, float h, float r, bool pressed)
{
    rows_t *R = L->ctx;
    if (i == 0) { fig_list_header(f, a, R->head, w / 2, 32); return; }
    if (R->kind[i] == 1) { fig_list_subheader(f, a, R->b[i].label, 28, 32); return; }
    if (R->kind[i] == 3) { pill_row_at(f, a); return; }      // the slider's own row (draw_moving draws it)
    if (R->kind[i] == 2) {          // a note
        fig_layer(fig_text_layer(&FIG_TYPE_BODY_SMALL, R->b[i].label, w - 48, 4, FIG_TEXT_CENTER), f, 24, 10, fig_theme()->onSurfaceVariant, a);
        return;
    }
    fig_button_draw(f, a, &R->b[i], 0, 0, w, h, r, 1, pressed);
}

static void rows_layout(rows_t *R, int n)
{
    R->L.n = n; R->L.draw = rows_item; R->L.ctx = R;
    R->L.h[0] = FIG_LIST_HEADER_H; R->L.w[0] = FIG_LIST_HEADER_W; R->L.r0[0] = 0;
    for (int i = 1; i < n; i++) {
        R->L.w[i] = R->kind[i] == 2 ? 340 : FIG_ROW_W;
        R->L.r0[i] = R->kind[i] ? 0 : FIG_RADIUS_L;
        R->L.h[i] = R->kind[i] == 1 ? 80 : R->kind[i] == 2 ? 140 : R->kind[i] == 3 ? 104 : (int16_t)fig_button_height(&R->b[i], FIG_ROW_W);
    }
    fig_list_reset(&R->L, FIG_LIST_PAD_TOP, FIG_LIST_PAD_BOTTOM, false);
}

// ----- Settings -----

static rows_t *Sp;                        // PSRAM
#define S (*Sp)
extern const fig_screen_t FIG_SCREEN_WIFI, FIG_SCREEN_VOLUME, FIG_SCREEN_BRIGHTNESS, FIG_SCREEN_BATTERY, FIG_SCREEN_ABOUT, FIG_SCREEN_DISPLAY, FIG_SCREEN_BRIGHT_HOURS, FIG_SCREEN_COLOUR;
static void off_after_name(char *out, size_t n, int sec) { if (!sec) snprintf(out, n, TR("Never")); else if (sec >= 60) snprintf(out, n, "%d min", (sec / 60) % 100); else snprintf(out, n, "%d s", sec % 100); }

/// This device's name, on the screen and to a computer that sets its Wi-Fi up over USB (core/improv.c): the setting "name".
const char *fig__device_name(void)
{
    static char name[33];
    if (!settings_get("name", name, sizeof name) || !name[0]) strcpy(name, "HOM32");
    return name;
}

// The rows, in their order, and those this board shows (fig_hw.h): Zigbee only with its radio; Volume is Lights on a board
// with LEDs and no speaker; Battery only with one. sRow[k] is the row shown k-th (1…), sN how many with the header.
enum { ROW_WIFI, ROW_ZIGBEE, ROW_HISTORY, ROW_LINK, ROW_WEATHER, ROW_VOLUME, ROW_DISPLAY, ROW_SHOWS, ROW_BATTERY, ROW_BUTTONS, ROW_CARD, ROW_SYSTEM, ROW_TIME, ROW_LANG, ROW_ABOUT, NROWS };
extern const fig_screen_t FIG_SCREEN_BUTTONS, FIG_SCREEN_CARD, FIG_SCREEN_DATETIME, FIG_SCREEN_LANGUAGE, FIG_SCREEN_LIGHTS, FIG_SCREEN_SYSTEM;
static const struct { int icon; const char *label; const fig_screen_t *to; } ROWS[NROWS] = {
    [ROW_WIFI] = { FIG_ICON_WIFI, "Wi-Fi", &FIG_SCREEN_WIFI }, [ROW_ZIGBEE] = { FIG_ICON_HUB, "Zigbee", &FIG_SCREEN_ZIGBEE },
    [ROW_HISTORY] = { FIG_ICON_BAR_CHART, TRN("History"), &FIG_SCREEN_HISTORY_SET },
    [ROW_LINK] = { FIG_ICON_DEVICES, "HOM32.link", &FIG_SCREEN_LINK },
    [ROW_WEATHER] = { FIG_ICON_PARTLY_CLOUDY_DAY, TRN("Weather"), &FIG_SCREEN_WEATHER },
    [ROW_VOLUME] = { FIG_ICON_VOLUME, TRN("Volume"), &FIG_SCREEN_VOLUME }, [ROW_DISPLAY] = { FIG_ICON_LIGHT_MODE, TRN("Display"), &FIG_SCREEN_DISPLAY },
    [ROW_SHOWS] = { FIG_ICON_TIMELAPSE, TRN("Clock shows"), &FIG_SCREEN_CLOCK_SHOWS }, [ROW_BATTERY] = { FIG_ICON_BATTERY, TRN("Battery"), &FIG_SCREEN_BATTERY },
    [ROW_BUTTONS] = { FIG_ICON_TARGET, TRN("Buttons"), &FIG_SCREEN_BUTTONS }, [ROW_CARD] = { FIG_ICON_SD_CARD, TRN("Memory card"), &FIG_SCREEN_CARD },
    [ROW_SYSTEM] = { FIG_ICON_SETTINGS, TRN("System"), &FIG_SCREEN_SYSTEM }, [ROW_TIME] = { FIG_ICON_SCHEDULE, TRN("Date & time"), &FIG_SCREEN_DATETIME },
    [ROW_LANG] = { FIG_ICON_LANGUAGE, TRN("Language"), &FIG_SCREEN_LANGUAGE }, [ROW_ABOUT] = { FIG_ICON_INFO, TRN("About"), &FIG_SCREEN_ABOUT } };
_Static_assert(NROWS < MAXROWS, "a row and its header");
static int sRow[NROWS + 1], sN;
static bool lightsRow(void) { return !fig_has(FIG_HW_SPEAKER) && fig_has(FIG_HW_LEDS); }
static bool row_here(int i)
{
    switch (i) {
    case ROW_ZIGBEE: case ROW_HISTORY: case ROW_LINK: return fig_has(FIG_HW_RADIO);
    case ROW_VOLUME: return fig_has(FIG_HW_SPEAKER) || fig_has(FIG_HW_LEDS);
    case ROW_SHOWS: return fig__face_is_tall();
    case ROW_BATTERY: return fig_has(FIG_HW_BATTERY);
    case ROW_BUTTONS: return fig__buttons_page();
    case ROW_CARD: return fig_has(FIG_HW_CARD);
    default: return true;
    }
}
static void card_line(char *out, size_t n);
static const char *const LIGHTS_NAME[4] = { TRN("Off"), TRN("Low"), TRN("Medium"), TRN("High") };
extern int fig__leds_strength(void);
extern void fig__leds_strength_set(int s);

static void zigbee_line(char *out, size_t n)
{
    const zb_net_t *z = zb_net();
    if (z->state == ZB_ON) snprintf(out, n, z->devices == 1 ? TR("1 device") : TR("%d devices"), z->devices);
    else snprintf(out, n, "%s", z->state == ZB_FAILED ? TR("Not running") : z->state == ZB_OFF || z->state == ZB_NONE ? TR("No network yet") : TR("Starting"));
}

static void settings_fill(void)
{
    extern void fig__datetime_row_line(char *out, size_t n);
    memset(S.kind, 0, sizeof S.kind);
    S.head = TR("Settings");
    sN = 1;
    for (int i = 0; i < NROWS; i++) {
        if (!row_here(i)) continue;
        char *const sub = S.sub[sN], off[12];
        const size_t n = sizeof S.sub[0];
        const bool lights = i == ROW_VOLUME && lightsRow();
        switch (i) {
        case ROW_WIFI: {
            char ssid[40] = "";
            settings_get("ssid", ssid, sizeof ssid);
            snprintf(sub, n, "%s", net_up() ? (ssid[0] ? ssid : TR("Connected")) : TR("Not connected"));
            break;
        }
        case ROW_ZIGBEE: zigbee_line(sub, n); break;
        case ROW_HISTORY: hist_line(sub, (int)n); break;
        case ROW_LINK: link_line(sub, (int)n); break;
        case ROW_WEATHER: wx_line(sub, (int)n); break;
        case ROW_VOLUME: if (lights) snprintf(sub, n, "%s", TR(LIGHTS_NAME[fig__leds_strength()])); else snprintf(sub, n, volume ? TR("%d of 10") : TR("Muted"), volume); break;
        case ROW_DISPLAY:
            off_after_name(off, sizeof off, fig_screen_off_after());
            if (fig_screen_off_after() > 0) snprintf(sub, n, TR("%d of 8 · off after %s"), fig_brightness(), off);
            else snprintf(sub, n, TR("%d of 8 · always on"), fig_brightness());
            break;
        case ROW_SHOWS: fig__tall_line(sub, n); break;
        case ROW_BATTERY: { const int bat = board_battery(NULL, NULL); snprintf(sub, n, "%d%%", bat < 0 ? 0 : bat); break; }
        case ROW_BUTTONS: snprintf(sub, n, TR("What each one does")); break;
        case ROW_CARD: card_line(sub, n); break;
        case ROW_SYSTEM: snprintf(sub, n, TR("Safe mode, reset")); break;
        case ROW_TIME: fig__datetime_row_line(sub, n); break;
        case ROW_LANG: snprintf(sub, n, "%s", fig_lang_name(fig_lang())); break;
        default: sub[0] = 0;
        }
        S.b[sN] = (fig_button_t){ .icon = lights ? FIG_ICON_LIGHTBULB : ROWS[i].icon, .label = lights ? TR("Lights") : TR(ROWS[i].label),
                                  .sub = sub[0] ? sub : NULL, .trailing = FIG_TRAIL_NONE };
        sRow[sN++] = i;
    }
}
static uint32_t sWords;                              // the language its rows were laid out in
static void settings_enter(void)
{
    if (!Sp) Sp = heap_caps_calloc(1, sizeof(rows_t), MALLOC_CAP_SPIRAM);
    if (!Sp) return;
    settings_fill(); rows_layout(&S, sN);
    sWords = fig_lang_version();
}
static void settings_step(float dt)
{
    if (!Sp) return;
    const int n = sN;
    settings_fill();
    if (sN != n) rows_layout(&S, sN);                    // (a battery put in or taken out)
    else if (sWords != fig_lang_version()) {             // other words, from the row that is still there
        const int anchor = S.L.sl.anchor;
        const float edge = S.L.sl.anchor_edge;
        const bool up = S.L.sl.anchor_up;
        rows_layout(&S, sN);
        S.L.sl.anchor = anchor; S.L.sl.anchor_edge = edge; S.L.sl.anchor_up = up;
    }
    sWords = fig_lang_version();
    fig_list_step(&S.L, dt);
}
static void settings_draw(const fig_xf_t *f, float a) { fig_list_draw(&S.L, f, a); }
static void settings_press(float x, float y, bool d) { fig_list_press(&S.L, x, y, d); }
static void settings_tap(float x, float y)
{
    const int k = fig_list_hit(&S.L, x, y);
    if (k < 1 || k >= sN) return;
    const int i = sRow[k];
    fig_sfx(FIG_SFX_CLICK);
    fig_nav_push(i == ROW_VOLUME && lightsRow() ? &FIG_SCREEN_LIGHTS : ROWS[i].to, FIG_ENTER_PUSH);
}
static bool settings_drag(int p, int axis, float dx, float dy, float v) { return fig_list_drag(&S.L, p, axis, dy); }
const fig_screen_t FIG_SCREEN_SETTINGS = { .name = "settings", .time = true, .enter = settings_enter, .step = settings_step,
                                         .draw = settings_draw, .press = settings_press, .tap = settings_tap, .drag = settings_drag };

// ----- Wi-Fi: sys/wifi_ui.c -----

// ----- Display: Brightness (the M pill as a row: it drags in place), by the hour (bright.c) and Screen off after (radio
// rows) -----

static const int OFF_AFTER[] = { 10, 15, 30, 60, 300, 0 };
#define NOFF (int)(sizeof OFF_AFTER / sizeof OFF_AFTER[0])
#define ROW_PILL 2                    // the pill's row
#define ROW_HOURS 3                   // its curve over the day
#define ROW_COLOUR 5                  // the colour of what is on or chosen (colour_ui.c)
#define ROW_OFF 7                     // the first radio
static rows_t *Dp;
#define Dsp (*Dp)
static void bright_format(float v, char *out, int n) { snprintf(out, n, "%d", (int)roundf(v * BRIGHT_STOPS)); }
static void bright_changed(float v, bool done, void *ctx)
{
    int b = (int)roundf(v * BRIGHT_STOPS);
    if (done) fig_brightness_set(b); else fig_brightness_preview(b);
}
static void display_fill(void)
{
    memset(Dsp.kind, 0, sizeof Dsp.kind);
    Dsp.head = TR("Display");
    Dsp.kind[1] = 1; Dsp.b[1].label = TR("Brightness");
    Dsp.kind[ROW_PILL] = 3;
    fig__brightness_words(Dsp.sub[ROW_HOURS], sizeof Dsp.sub[ROW_HOURS]);
    Dsp.b[ROW_HOURS] = (fig_button_t){ .icon = FIG_ICON_SCHEDULE, .label = TR("By the hour"), .sub = Dsp.sub[ROW_HOURS], .kind = fig__brightness_by_hour() ? FIG_BTN_TONAL : FIG_BTN_CONTAINER };
    Dsp.kind[ROW_COLOUR - 1] = 1; Dsp.b[ROW_COLOUR - 1].label = TR("Colour");
    const char *own = fig__colour_name();
    Dsp.b[ROW_COLOUR] = (fig_button_t){ .draw_avatar = fig__colour_disc, .label = own ? own : TR("Another"), .kind = FIG_BTN_CONTAINER };
    Dsp.kind[ROW_OFF - 1] = 1; Dsp.b[ROW_OFF - 1].label = TR("Screen off after");
    for (int k = 0; k < NOFF; k++) {
        bool on = fig_screen_off_after() == OFF_AFTER[k];
        off_after_name(Dsp.sub[ROW_OFF + k], sizeof Dsp.sub[ROW_OFF + k], OFF_AFTER[k]);
        Dsp.b[ROW_OFF + k] = (fig_button_t){ .icon = -1, .label = Dsp.sub[ROW_OFF + k], .sub = OFF_AFTER[k] ? NULL : TR("Clock after 1 min"), .kind = on ? FIG_BTN_TONAL : FIG_BTN_CONTAINER,
                                     .trailing = on ? FIG_TRAIL_RADIO_ON : FIG_TRAIL_RADIO_OFF };
    }
}
static void display_enter(void)
{
    if (!Dp) Dp = heap_caps_calloc(1, sizeof(rows_t), MALLOC_CAP_SPIRAM);
    pills_alloc();
    if (!Dp || !Pl) return;
    display_fill(); rows_layout(&Dsp, ROW_OFF + NOFF);
    Pl->rowV = fig_brightness() / (float)BRIGHT_STOPS;
    Pl->row = (fig_pill_t){ .axis = FIG_PILL_H, .size = FIG_PILL_M, .value = &Pl->rowV, .stops = BRIGHT_AT, .n = BRIGHT_STOPS,
                            .icon = FIG_ICON_LIGHT_MODE, .format = bright_format, .changed = bright_changed, .no_fold = true, .nub = 112 };
    fig_pill_init(&Pl->row);
}
static void display_step(float dt)
{
    if (!Dp || !Pl) return;
    display_fill(); fig_list_step(&Dsp.L, dt);
    if (!Pl->row.st.dragging) Pl->rowV = fig_brightness() / (float)BRIGHT_STOPS;
    fig_pill_step(&Pl->row, dt);
}
static void display_draw(const fig_xf_t *f, float a) { if (Pl) Pl->rowShown = false; if (Dp) fig_list_draw(&Dsp.L, f, a); }
static void display_moving(const fig_xf_t *f, float a) { if (Pl && Pl->rowShown) fig_pill_draw(&Pl->rowF, Pl->rowA, &Pl->row); }
static bool display_box(int b[4]) { return Pl && Pl->rowShown && fig_pill_moving_box(&Pl->row, b); }
static bool display_claim(float x, float y) { return Pl && Pl->rowShown && fig_pill_swipe_claim(&Pl->row, x, y); }
static void display_press(float x, float y, bool d) { fig_list_press(&Dsp.L, x, y, d); if (Pl) fig_pill_press(&Pl->row, x, y, d && Pl->rowShown); }
static void display_tap(float x, float y)
{
    if (Pl && Pl->rowShown && fig_pill_tap(&Pl->row, x, y)) return;
    int i = fig_list_hit(&Dsp.L, x, y);
    if (i == ROW_HOURS) { fig_sfx(FIG_SFX_CLICK); fig_nav_push(&FIG_SCREEN_BRIGHT_HOURS, FIG_ENTER_PUSH); return; }
    if (i == ROW_COLOUR) { fig_sfx(FIG_SFX_CLICK); fig_nav_push(&FIG_SCREEN_COLOUR, FIG_ENTER_PUSH); return; }
    if (i < ROW_OFF || i >= ROW_OFF + NOFF) return;
    fig_sfx(FIG_SFX_CLICK);
    fig_screen_off_after_set(OFF_AFTER[i - ROW_OFF]);
}
static bool display_drag(int p, int axis, float dx, float dy, float v)
{
    if (Pl && (Pl->row.st.dragging || (p == FIG_DRAG_BEGIN && axis == 0))) return fig_pill_drag(&Pl->row, p, axis, dx, dy, v);
    return fig_list_drag(&Dsp.L, p, axis, dy);
}
const fig_screen_t FIG_SCREEN_DISPLAY = { .name = "display", .time = true, .enter = display_enter, .step = display_step,
                                        .draw = display_draw, .press = display_press, .tap = display_tap, .drag = display_drag,
                                        .draw_moving = display_moving, .moving_box = display_box, .swipe_claim = display_claim };

// ----- Volume and Brightness: the disc pill. The page is the slider; a swipe right is back; mute stays quick settings' tile -----

static void still(const fig_xf_t *f, float a) { (void)f; (void)a; }

static void vol_format(float v, char *out, int n) { int i = (int)roundf(v * 10); if (i) snprintf(out, n, "%d", i); else snprintf(out, n, TR("Off")); }
static void vol_changed(float v, bool done, void *ctx)
{
    int i = (int)roundf(v * 10);
    if (done) fig_volume_set(i); else fig_volume_preview(i);
}
static void volume_enter(void)
{
    pills_alloc();
    if (!Pl) return;
    Pl->volV = volume / 10.0f;
    Pl->vol = (fig_pill_t){ .axis = FIG_PILL_V, .size = FIG_PILL_DISC, .value = &Pl->volV, .stops = VOL_AT, .n = VOL_STOPS,
                            .icon = FIG_ICON_VOLUME, .icon_off = FIG_ICON_VOLUME_OFF, .format = vol_format, .changed = vol_changed };
    fig_pill_init(&Pl->vol);
}
static void volume_step(float dt) { if (!Pl) return; if (!Pl->vol.st.dragging) Pl->volV = volume / 10.0f; fig_pill_step(&Pl->vol, dt); }
static void volume_moving(const fig_xf_t *f, float a) { if (Pl) fig_pill_draw(f, a, &Pl->vol); }
static bool volume_box(int b[4]) { return Pl && fig_pill_moving_box(&Pl->vol, b); }
static void volume_press(float x, float y, bool down) { if (Pl) fig_pill_press(&Pl->vol, x, y, down); }
static void volume_tap(float x, float y) { if (Pl) fig_pill_tap(&Pl->vol, x, y); }
static bool volume_drag(int p, int axis, float dx, float dy, float v) { return Pl && fig_pill_drag(&Pl->vol, p, axis, dx, dy, v); }
const fig_screen_t FIG_SCREEN_VOLUME = { .name = "volume", .enter = volume_enter, .step = volume_step, .draw = still, .draw_moving = volume_moving,
                                         .moving_box = volume_box, .press = volume_press, .tap = volume_tap, .drag = volume_drag };

static void bright_enter(void)
{
    pills_alloc();
    if (!Pl) return;
    Pl->brightV = fig_brightness() / (float)BRIGHT_STOPS;
    Pl->bright = (fig_pill_t){ .axis = FIG_PILL_V, .size = FIG_PILL_DISC, .value = &Pl->brightV, .stops = BRIGHT_AT, .n = BRIGHT_STOPS,
                               .icon = FIG_ICON_LIGHT_MODE, .format = bright_format, .changed = bright_changed };
    fig_pill_init(&Pl->bright);
}
static void bright_step(float dt) { if (!Pl) return; if (!Pl->bright.st.dragging) Pl->brightV = fig_brightness() / (float)BRIGHT_STOPS; fig_pill_step(&Pl->bright, dt); }
static void bright_moving(const fig_xf_t *f, float a) { if (Pl) fig_pill_draw(f, a, &Pl->bright); }
static bool bright_box(int b[4]) { return Pl && fig_pill_moving_box(&Pl->bright, b); }
static void bright_press(float x, float y, bool down) { if (Pl) fig_pill_press(&Pl->bright, x, y, down); }
static void bright_tap(float x, float y) { if (Pl) fig_pill_tap(&Pl->bright, x, y); }
static bool bright_drag(int p, int axis, float dx, float dy, float v) { return Pl && fig_pill_drag(&Pl->bright, p, axis, dx, dy, v); }
const fig_screen_t FIG_SCREEN_BRIGHTNESS = { .name = "brightness", .enter = bright_enter, .step = bright_step, .draw = still, .draw_moving = bright_moving,
                                             .moving_box = bright_box, .press = bright_press, .tap = bright_tap, .drag = bright_drag };

// ----- Lights (a board with LEDs: leds.c): the disc pill, four stops; the LEDs show each as it's turned to -----

static float lightsV;
static fig_pill_t lightsP;
static void lights_format(float v, char *out, int n) { snprintf(out, n, "%s", TR(LIGHTS_NAME[(int)roundf(v * 3)])); }
static void lights_changed(float v, bool done, void *ctx) { fig__leds_strength_set((int)roundf(v * 3)); }
static const float LIGHTS_AT[4] = { 0, 1 / 3.0f, 2 / 3.0f, 1 };
static void lights_enter(void)
{
    lightsV = fig__leds_strength() / 3.0f;
    lightsP = (fig_pill_t){ .axis = FIG_PILL_V, .size = FIG_PILL_DISC, .value = &lightsV, .stops = LIGHTS_AT, .n = 4,
                            .icon = FIG_ICON_LIGHTBULB, .format = lights_format, .changed = lights_changed };
    fig_pill_init(&lightsP);
}
static void lights_step(float dt) { fig_pill_step(&lightsP, dt); }
static void lights_moving(const fig_xf_t *f, float a) { fig_pill_draw(f, a, &lightsP); }
static bool lights_box(int b[4]) { return fig_pill_moving_box(&lightsP, b); }
static void lights_press(float x, float y, bool down) { fig_pill_press(&lightsP, x, y, down); }
static void lights_tap(float x, float y) { fig_pill_tap(&lightsP, x, y); }
static bool lights_drag(int p, int axis, float dx, float dy, float v) { return fig_pill_drag(&lightsP, p, axis, dx, dy, v); }
const fig_screen_t FIG_SCREEN_LIGHTS = { .name = "lights", .enter = lights_enter, .step = lights_step, .draw = still, .draw_moving = lights_moving,
                                         .moving_box = lights_box, .press = lights_press, .tap = lights_tap, .drag = lights_drag };

// ----- battery -----

static fig_spring_t batP;
static struct { int pct; bool usb, charging; } bat;      // pct < 0: none fitted
static void battery_enter(void)
{
    fig_spring_init(&batP, 0, FIG_SPRING_WEAR_EXPRESSIVE_SLOW_SPATIAL, 0.001f);
    bat.pct = board_battery(&bat.usb, &bat.charging);
}
static void battery_step(float dt)
{
    bat.pct = board_battery(&bat.usb, &bat.charging);
    fig_spring_to(&batP, clamp01(bat.pct / 100.0f));
    fig_spring_step(&batP, dt);
}
static void battery_draw(const fig_xf_t *f, float a)
{
    const fig_theme_t *th = fig_theme();
    // the ring: 12 dp, 2 dp from the edge, a 60° gap at the top for TimeText
    const float r = 217, a0 = -PI_F / 2 + PI_F / 6, sweep = 2 * PI_F * (1 - 60.0f / 360);
    fig_rim_arc(f, r, 24, a0, a0 + sweep, th->surfaceContainer, a);
    float p = clamp01(batP.value);
    if (p > 0.002f) fig_rim_arc(f, r, 24, a0, a0 + sweep * p, th->primary, a);
    fig_icon(f, FIG_ICON_BATTERY, C, 162, 48, th->onSurfaceVariant, a);
    char b[16];
    if (bat.pct < 0) snprintf(b, sizeof b, "--"); else snprintf(b, sizeof b, "%d%%", bat.pct);
    fig_text_c(&FIG_TYPE_NUMERAL_LARGE, b, f, C, 186, th->onSurface, a);
    fig_text_c(&FIG_TYPE_BODY_MEDIUM, bat.pct < 0 ? TR("No battery") : bat.usb ? TR("On USB power") : TR("On battery"), f, C, 282, th->onSurface, a);
    fig_text_c(&FIG_TYPE_BODY_SMALL, bat.pct < 0 ? TR("On USB power") : bat.charging ? TR("Charging") : TR("Not charging"), f, C, 318, th->onSurfaceVariant, a);
}
const fig_screen_t FIG_SCREEN_BATTERY = { .name = "battery", .time = true, .enter = battery_enter, .step = battery_step, .draw = battery_draw };

// ----- about: cards of facts -----

static fig_list_t *abp;
#define ab (*abp)
static char nameLine[40], systemLine[48];
static const char *const AB[][2] = {
    { TRN("Name"), "" },
    { TRN("Device"), "" },
    { TRN("Screen"), "" },
    { TRN("System"), "" },
};
static char screenLine[48];
/// Row i's value (the board's own: board.h)
static const char *about_value(int i)
{
    switch (i) {
    case 1: return nameLine;
    case 2: return board_name();
    case 3: return screenLine;
    case 4: return systemLine;
    default: return "";
    }
}
static void about_item(fig_list_t *L, int i, const fig_xf_t *f, float a, float w, float h, float r, bool pressed)
{
    const fig_theme_t *th = fig_theme();
    if (i == 0) { fig_list_header(f, a, TR("About"), w / 2, 32); return; }
    fig_rrect(f, 0, 0, w, h, r, th->surfaceContainer, a);
    fig_text(&FIG_TYPE_TITLE_MEDIUM, TR(AB[i - 1][0]), f, 28, 24, th->onSurface, a);
    fig_layer(fig_text_layer(&FIG_TYPE_BODY_LARGE, about_value(i), 358, 4, FIG_TEXT_LEFT), f, 28, 24 + 36 + 4, th->onSurfaceVariant, a);
}
static void about_enter(void)
{
    if (!abp) abp = fig_list_alloc();
    if (!abp) return;
    snprintf(systemLine, sizeof systemLine, FIG_OS_VERSION ", %s", fig_os_commit());
    snprintf(nameLine, sizeof nameLine, "%s", fig__device_name());
    snprintf(screenLine, sizeof screenLine, "%d \xC3\x97 %d px %s", FIG_W, FIG_H,
             board_caps() & BOARD_CAP_EMISSIVE ? "AMOLED, CO5300" : "IPS LCD, GC9A01");
    ab.n = 5; ab.draw = about_item;
    ab.h[0] = FIG_LIST_HEADER_H; ab.w[0] = FIG_LIST_HEADER_W; ab.r0[0] = 0;
    for (int i = 1; i < 5; i++) {
        const fig_text_layer_t *t = fig_text_layer(&FIG_TYPE_BODY_LARGE, about_value(i), 358, 4, FIG_TEXT_LEFT);
        ab.h[i] = (int16_t)(24 + 36 + 4 + (t ? t->box_h : 36) + 24); ab.w[i] = FIG_ROW_W; ab.r0[i] = FIG_RADIUS_L;
    }
    fig_list_reset(&ab, FIG_LIST_PAD_TOP, FIG_LIST_PAD_BOTTOM + FIG_SPACE_XL + FIG_SPACE_S, false);      // (a tall card at the end: clear of the round glass)
}
static void about_step(float dt) { fig_list_step(&ab, dt); }
static void about_draw(const fig_xf_t *f, float a) { fig_list_draw(&ab, f, a); }
static bool about_drag(int p, int axis, float dx, float dy, float v) { return fig_list_drag(&ab, p, axis, dy); }
const fig_screen_t FIG_SCREEN_ABOUT = { .name = "about", .time = true, .enter = about_enter, .step = about_step, .draw = about_draw, .drag = about_drag };

// ----- Memory card (a board with a microSD slot; fig_files.h): looked at when the page opens, and by a tap -----

static rows_t *Qp;
static int cardAsk;                       // the look that's running (its id), or 0
static uint32_t cardSaw;
static void gb_text(char *out, size_t n, uint64_t b)
{
    const unsigned mb = (unsigned)(b / 1000000);
    if (mb < 10000) snprintf(out, n, mb < 1000 ? "%u MB" : "%u.%u GB", mb < 1000 ? mb : mb / 1000, mb % 1000 / 100);
    else snprintf(out, n, "%u GB", mb / 1000);
}
static void card_line(char *out, size_t n)
{
    fig_card_t c;
    char all[16], left[16];
    fig_card(&c);
    gb_text(all, sizeof all, c.total ? c.total : c.bytes); gb_text(left, sizeof left, c.free);
    if (c.state == FIG_CARD_READY && c.total) snprintf(out, n, TR("%s free of %s"), left, all);
    else if (c.state == FIG_CARD_READY) snprintf(out, n, "%s", all);
    else snprintf(out, n, "%s", c.state == FIG_CARD_UNREADABLE ? TR("Can\xE2\x80\x99t be read") : c.state == FIG_CARD_NONE ? TR("No card") : "microSD");
}
static void card_fill(void)
{
    fig_card_t c;
    fig_card(&c);
    memset(Qp->kind, 0, sizeof Qp->kind);
    Qp->head = TR("Memory card");
    if (cardAsk) snprintf(Qp->sub[1], sizeof Qp->sub[1], TR("Looking at the card"));
    else card_line(Qp->sub[1], sizeof Qp->sub[1]);
    snprintf(Qp->sub[2], sizeof Qp->sub[2], "%s", c.state == FIG_CARD_READY && c.name[0] ? c.name : "microSD");    // (row 2 has none: the name's place)
    Qp->b[1] = (fig_button_t){ .icon = FIG_ICON_SD_CARD, .label = Qp->sub[2], .sub = Qp->sub[1] };
    Qp->b[2] = (fig_button_t){ .icon = FIG_ICON_REFRESH, .label = TRC("card", "Look again") };
    Qp->kind[3] = 2;
    Qp->b[3].label = c.state == FIG_CARD_UNREADABLE ? TR("HOM32 reads FAT32 cards. A computer can format this one, which erases it.")
                     : c.state == FIG_CARD_READY ? TR("Before you take it out, wait 20 seconds after it was last used.") : TR("Put a microSD card in the slot. HOM32 reads FAT32.");
}
static void card_got(const fig_files_result_t *r, void *ctx) { (void)r; (void)ctx; cardAsk = 0; if (Qp) card_fill(); }
static void card_ask(void)
{
    if (cardAsk) return;
    const int id = fig_card_look(card_got, NULL);
    cardAsk = id > 0 ? id : 0;
    card_fill();
}
static void card_enter(void)
{
    if (!Qp) Qp = heap_caps_calloc(1, sizeof(rows_t), MALLOC_CAP_SPIRAM);
    if (!Qp) return;
    card_ask(); rows_layout(Qp, 4);
}
static void card_step(float dt)
{
    if (!Qp) return;
    if (cardSaw != fig_card_version()) { cardSaw = fig_card_version(); card_fill(); }
    fig_list_step(&Qp->L, dt);
}
static void card_draw(const fig_xf_t *f, float a) { if (Qp) fig_list_draw(&Qp->L, f, a); }
static void card_press(float x, float y, bool d) { if (Qp) fig_list_press(&Qp->L, x, y, d); }
static void card_tap(float x, float y)
{
    if (!Qp || fig_list_hit(&Qp->L, x, y) != 2) return;
    fig_sfx(FIG_SFX_CLICK);
    card_ask();
}
static bool card_drag(int p, int axis, float dx, float dy, float v) { return Qp ? fig_list_drag(&Qp->L, p, axis, dy) : false; }
const fig_screen_t FIG_SCREEN_CARD = { .name = "memory card", .time = true, .enter = card_enter, .step = card_step, .draw = card_draw,
                                       .press = card_press, .tap = card_tap, .drag = card_drag };

// ----- their memory, given back once they have left -----

void fig__settings_sweep(void)
{
    static const fig_screen_t *const PILLS[] = { &FIG_SCREEN_DISPLAY, &FIG_SCREEN_VOLUME, &FIG_SCREEN_BRIGHTNESS }, *const LIST = &FIG_SCREEN_SETTINGS, *const CARD = &FIG_SCREEN_CARD;
    fig__page_sweep((void **)&Sp, &LIST, 1);
    fig__page_sweep((void **)&Dp, PILLS, 1);
    fig__page_sweep((void **)&Pl, PILLS, 3);
    fig__page_sweep((void **)&Qp, &CARD, 1);
}
