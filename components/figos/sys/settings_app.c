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
#include "../hub/hub.h"
#include "../hub/zigbee.h"
#include "tall.h"

#define C 233.0f
#define PI_F FIG_PI
static inline float clamp01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }

// ----- the device -----

static int volume = 7, volumeBefore = 7, brightness = 8;

void fig_device_apply(void)
{
    char b[8];
    if (settings_get("vol", b, sizeof b)) volume = atoi(b);
    if (settings_get("bright", b, sizeof b)) brightness = atoi(b);
    if (volume < 0 || volume > 10) volume = 7;
    if (brightness < 1 || brightness > 8) brightness = 8;
    audio_volume(volume * 10);
    board_brightness(brightness * 100 / 8);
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
int fig_brightness(void) { return brightness; }
void fig_brightness_preview(int v) { brightness = v < 1 ? 1 : v > 8 ? 8 : v; board_brightness(brightness * 100 / 8); }
void fig_brightness_set(int v)
{
    char b[8];
    brightness = v < 1 ? 1 : v > 8 ? 8 : v;
    board_brightness(brightness * 100 / 8);
    snprintf(b, sizeof b, "%d", brightness);
    settings_set("bright", b);
}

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

#define MAXROWS 16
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
extern const fig_screen_t FIG_SCREEN_WIFI, FIG_SCREEN_VOLUME, FIG_SCREEN_BRIGHTNESS, FIG_SCREEN_BATTERY, FIG_SCREEN_ABOUT, FIG_SCREEN_DISPLAY;
static void off_after_name(char *out, size_t n, int sec) { if (!sec) snprintf(out, n, "Never"); else if (sec >= 60) snprintf(out, n, "%d min", (sec / 60) % 100); else snprintf(out, n, "%d s", sec % 100); }

/// This device's name, on the screen and to a computer that sets its Wi-Fi up over USB (core/improv.c): the setting "name".
const char *fig__device_name(void)
{
    static char name[33];
    if (!settings_get("name", name, sizeof name) || !name[0]) strcpy(name, "figOS");
    return name;
}

// The rows this board shows (fig_hw.h): Zigbee only with its radio; Volume is Lights on a board with LEDs and no speaker; Battery only with one.
// sRow[k] is the row shown k-th (1…), sN how many with the header.
static int sRow[15], sN;
static bool lightsRow(void) { return !fig_has(FIG_HW_SPEAKER) && fig_has(FIG_HW_LEDS); }
static void settings_rows(void)
{
    sN = 1;
    for (int i = 1; i < 11; i++) {
        if (i == 9 || (i == 2 && !fig_has(FIG_HW_RADIO))) continue;
        if (i == 3 && !fig_has(FIG_HW_SPEAKER) && !fig_has(FIG_HW_LEDS)) continue;
        if (i == 5 && !fig_has(FIG_HW_BATTERY)) continue;
        sRow[sN++] = i;
        if (i == 8 && fig__face_is_tall()) sRow[sN++] = 14;
        if (i == 6 && fig_has(FIG_HW_SIDE_BUTTON)) sRow[sN++] = 12;
        if (i == 6 && fig_has(FIG_HW_CARD)) sRow[sN++] = 13;
    }
    sRow[sN++] = 11;                                     // Date & time, last (sys/datetime_ui.c)
}
extern const fig_app_t *fig__side_app(void);
static const char *side_name(void) { const fig_app_t *a = fig__side_app(); return a ? a->name : "quick settings"; }
static void card_line(char *out, size_t n);
static const char *const LIGHTS_NAME[4] = { "Off", "Low", "Medium", "High" };
extern int fig__leds_strength(void);
extern void fig__leds_strength_set(int s);

static void zigbee_line(char *out, size_t n)
{
    const zb_net_t *z = zb_net();
    if (z->state == ZB_ON) snprintf(out, n, z->devices == 1 ? "1 device" : "%d devices", z->devices);
    else snprintf(out, n, "%s", z->state == ZB_FAILED ? "Not running" : z->state == ZB_OFF || z->state == ZB_NONE ? "No network yet" : "Starting");
}

static void settings_fill(void)
{
    char ssid[40] = "";
    settings_get("ssid", ssid, sizeof ssid);
    int bat = board_battery(NULL, NULL);
    memset(S.kind, 0, sizeof S.kind);
    S.head = "Settings";
    snprintf(S.sub[1], sizeof S.sub[1], "%s", net_up() ? (ssid[0] ? ssid : "Connected") : "Not connected");
    zigbee_line(S.sub[2], sizeof S.sub[2]);
    snprintf(S.sub[3], sizeof S.sub[3], volume ? "%d of 10" : "Muted", volume);
    char off[12];
    off_after_name(off, sizeof off, fig_screen_off_after());
    if (fig_screen_off_after() > 0) snprintf(S.sub[4], sizeof S.sub[4], "%d of 8 · off after %s", brightness, off);
    else snprintf(S.sub[4], sizeof S.sub[4], "%d of 8 · always on", brightness);
    snprintf(S.sub[5], sizeof S.sub[5], "%d%%", bat < 0 ? 0 : bat);
    const struct { int icon; const char *label; } rows[] = { { 0 }, { FIG_ICON_WIFI, "Wi-Fi" }, { FIG_ICON_HUB, "Zigbee" },
        { FIG_ICON_VOLUME, "Volume" }, { FIG_ICON_LIGHT_MODE, "Display" }, { FIG_ICON_BATTERY, "Battery" }, { FIG_ICON_PLAY, "Gestures" },
        { FIG_ICON_INFO, "About" }, { FIG_ICON_WATCH, "Face" }, { 0 }, { FIG_ICON_SETTINGS, "System" },
        { FIG_ICON_SCHEDULE, "Date & time" }, { FIG_ICON_BOLT, "Side button" }, { FIG_ICON_SD_CARD, "Memory card" },
        { FIG_ICON_TIMELAPSE, "Clock shows" } };
    if (fig_has(FIG_HW_SIDE_BUTTON)) snprintf(S.sub[12], sizeof S.sub[12], "Opens %s", side_name());
    if (fig_has(FIG_HW_CARD)) card_line(S.sub[13], sizeof S.sub[13]);
    { extern void fig__datetime_row_line(char *out, size_t n); fig__datetime_row_line(S.sub[11], sizeof S.sub[11]); }
    snprintf(S.sub[6], sizeof S.sub[6], "Take the tour");
    snprintf(S.sub[8], sizeof S.sub[8], "%s", fig__face_name());            // Face: the current one (an app's name too)
    fig__tall_line(S.sub[14], sizeof S.sub[14]);
    snprintf(S.sub[10], sizeof S.sub[10], "Safe mode, reset");
    if (lightsRow()) snprintf(S.sub[3], sizeof S.sub[3], "%s", LIGHTS_NAME[fig__leds_strength()]);
    settings_rows();
    for (int k = 1; k < sN; k++) {
        int i = sRow[k];
        bool lights = i == 3 && lightsRow();
        S.b[k] = (fig_button_t){ .icon = lights ? FIG_ICON_LIGHTBULB : rows[i].icon, .label = lights ? "Lights" : rows[i].label,
                                 .sub = i != 7 ? S.sub[i] : NULL, .trailing = FIG_TRAIL_NONE };
    }
}
static void settings_enter(void)
{
    if (!Sp) Sp = heap_caps_calloc(1, sizeof(rows_t), MALLOC_CAP_SPIRAM);
    if (!Sp) return;
    settings_fill(); rows_layout(&S, sN);
}
static void settings_step(float dt)
{
    if (!Sp) return;
    const int n = sN;
    settings_fill();
    if (sN != n) rows_layout(&S, sN);                    // (a battery put in or taken out)
    fig_list_step(&S.L, dt);
}
static void settings_draw(const fig_xf_t *f, float a) { fig_list_draw(&S.L, f, a); }
static void settings_press(float x, float y, bool d) { fig_list_press(&S.L, x, y, d); }
static void settings_tap(float x, float y)
{
    extern const fig_screen_t FIG_SCREEN_SYSTEM;
    extern const fig_screen_t FIG_SCREEN_LIGHTS;
    extern const fig_screen_t FIG_SCREEN_DATETIME, FIG_SCREEN_SIDE, FIG_SCREEN_CARD;
    static const fig_screen_t *to[] = { NULL, &FIG_SCREEN_WIFI, &FIG_SCREEN_ZIGBEE, &FIG_SCREEN_VOLUME, &FIG_SCREEN_DISPLAY, &FIG_SCREEN_BATTERY, NULL, &FIG_SCREEN_ABOUT, NULL, NULL, &FIG_SCREEN_SYSTEM, &FIG_SCREEN_DATETIME, &FIG_SCREEN_SIDE, &FIG_SCREEN_CARD, &FIG_SCREEN_CLOCK_SHOWS };
    int k = fig_list_hit(&S.L, x, y);
    if (k < 1 || k >= sN) return;
    int i = sRow[k];
    if (i == 3 && lightsRow()) { fig_sfx(FIG_SFX_CLICK); fig_nav_push(&FIG_SCREEN_LIGHTS, FIG_ENTER_PUSH); return; }
    fig_sfx(FIG_SFX_CLICK);
    if (i == 6) { fig_tour_start(); return; }            // Gestures: the tour, from the face
    if (i == 8) { fig__face_change(); return; }          // Face: home and the picker (also when an app is the face)
    fig_nav_push(to[i], FIG_ENTER_PUSH);
}
static bool settings_drag(int p, int axis, float dx, float dy, float v) { return fig_list_drag(&S.L, p, axis, dy); }
const fig_screen_t FIG_SCREEN_SETTINGS = { .name = "settings", .time = true, .enter = settings_enter, .step = settings_step,
                                         .draw = settings_draw, .press = settings_press, .tap = settings_tap, .drag = settings_drag };

// ----- Wi-Fi: sys/wifi_ui.c -----

// ----- Display: Brightness (the M pill as a row: it drags in place) and Screen off after (radio rows) -----

static const int OFF_AFTER[] = { 10, 15, 30, 60, 300, 0 };
#define NOFF (int)(sizeof OFF_AFTER / sizeof OFF_AFTER[0])
#define ROW_PILL 2                    // the pill's row
#define ROW_OFF 4                     // the first radio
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
    Dsp.head = "Display";
    Dsp.kind[1] = 1; Dsp.b[1].label = "Brightness";
    Dsp.kind[ROW_PILL] = 3;
    Dsp.kind[3] = 1; Dsp.b[3].label = "Screen off after";
    for (int k = 0; k < NOFF; k++) {
        bool on = fig_screen_off_after() == OFF_AFTER[k];
        off_after_name(Dsp.sub[ROW_OFF + k], sizeof Dsp.sub[ROW_OFF + k], OFF_AFTER[k]);
        Dsp.b[ROW_OFF + k] = (fig_button_t){ .icon = -1, .label = Dsp.sub[ROW_OFF + k], .sub = OFF_AFTER[k] ? NULL : "Dims after 1 min", .kind = on ? FIG_BTN_TONAL : FIG_BTN_CONTAINER,
                                     .trailing = on ? FIG_TRAIL_RADIO_ON : FIG_TRAIL_RADIO_OFF };
    }
}
static void display_enter(void)
{
    if (!Dp) Dp = heap_caps_calloc(1, sizeof(rows_t), MALLOC_CAP_SPIRAM);
    pills_alloc();
    if (!Dp || !Pl) return;
    display_fill(); rows_layout(&Dsp, ROW_OFF + NOFF);
    Pl->rowV = brightness / (float)BRIGHT_STOPS;
    Pl->row = (fig_pill_t){ .axis = FIG_PILL_H, .size = FIG_PILL_M, .value = &Pl->rowV, .stops = BRIGHT_AT, .n = BRIGHT_STOPS,
                            .icon = FIG_ICON_LIGHT_MODE, .format = bright_format, .changed = bright_changed, .no_fold = true, .nub = 112 };
    fig_pill_init(&Pl->row);
}
static void display_step(float dt)
{
    if (!Dp || !Pl) return;
    display_fill(); fig_list_step(&Dsp.L, dt);
    if (!Pl->row.st.dragging) Pl->rowV = brightness / (float)BRIGHT_STOPS;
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

static void vol_format(float v, char *out, int n) { int i = (int)roundf(v * 10); if (i) snprintf(out, n, "%d", i); else snprintf(out, n, "Off"); }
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
    Pl->brightV = brightness / (float)BRIGHT_STOPS;
    Pl->bright = (fig_pill_t){ .axis = FIG_PILL_V, .size = FIG_PILL_DISC, .value = &Pl->brightV, .stops = BRIGHT_AT, .n = BRIGHT_STOPS,
                               .icon = FIG_ICON_LIGHT_MODE, .format = bright_format, .changed = bright_changed };
    fig_pill_init(&Pl->bright);
}
static void bright_step(float dt) { if (!Pl) return; if (!Pl->bright.st.dragging) Pl->brightV = brightness / (float)BRIGHT_STOPS; fig_pill_step(&Pl->bright, dt); }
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
static void lights_format(float v, char *out, int n) { snprintf(out, n, "%s", LIGHTS_NAME[(int)roundf(v * 3)]); }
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
    fig_text_c(&FIG_TYPE_BODY_MEDIUM, bat.pct < 0 ? "No battery" : bat.usb ? "On USB power" : "On battery", f, C, 282, th->onSurface, a);
    fig_text_c(&FIG_TYPE_BODY_SMALL, bat.pct < 0 ? "On USB power" : bat.charging ? "Charging" : "Not charging", f, C, 318, th->onSurfaceVariant, a);
}
const fig_screen_t FIG_SCREEN_BATTERY = { .name = "battery", .time = true, .enter = battery_enter, .step = battery_step, .draw = battery_draw };

// ----- about: cards of facts -----

static fig_list_t *abp;
#define ab (*abp)
static char nameLine[40], systemLine[48];
static const char *const AB[][2] = {
    { "Name", "" },
    { "Device", "" },
    { "Screen", "" },
    { "System", "" },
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
    if (i == 0) { fig_list_header(f, a, "About", w / 2, 32); return; }
    fig_rrect(f, 0, 0, w, h, r, th->surfaceContainer, a);
    fig_text(&FIG_TYPE_TITLE_MEDIUM, AB[i - 1][0], f, 28, 24, th->onSurface, a);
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

static void app_avatar(const fig_xf_t *f, float a, float cx, float cy, float size, void *ctx)
{
    const fig_app_t *app = ctx;
    fig__set_theme(fig_theme_for_seed(fig_app_seed(app)));
    const fig_theme_t *th = fig_theme();
    if (app->icon_image || app->draw_icon) fig_app_icon(f, a, app, cx, cy, size);
    else { fig_circle(f, cx, cy, size / 2, th->onPrimaryContainer, a); fig_icon(f, app->icon, cx, cy, size * 0.55f, th->primaryContainer, a); }
    fig__set_theme(NULL);
}

// ----- Side button (a board with a third one): the devices, or quick settings; radio rows -----

extern void fig__side_app_set(const char *id);
static rows_t *Kp;
static void side_fill(void)
{
    memset(Kp->kind, 0, sizeof Kp->kind);
    Kp->head = "Side button";
    Kp->kind[1] = 1; Kp->b[1].label = "A press opens";
    const fig_app_t *now = fig__side_app();
    int n = 2;
    for (int i = -1; i < fig_app_count() && n < MAXROWS; i++) {
        const fig_app_t *a = i < 0 ? NULL : fig_app_at(i);
        if (a && !a->on_open) continue;
        Kp->b[n++] = (fig_button_t){ .icon = a ? -1 : FIG_ICON_SETTINGS, .draw_avatar = a ? app_avatar : NULL, .ctx = (void *)a, .label = a ? a->name : "Quick settings",
                                     .kind = a == now ? FIG_BTN_TONAL : FIG_BTN_CONTAINER, .trailing = a == now ? FIG_TRAIL_RADIO_ON : FIG_TRAIL_RADIO_OFF };
    }
    Kp->L.n = n;
}
static void side_enter(void)
{
    if (!Kp) Kp = heap_caps_calloc(1, sizeof(rows_t), MALLOC_CAP_SPIRAM);
    if (!Kp) return;
    side_fill(); rows_layout(Kp, Kp->L.n);
}
static void side_step(float dt) { if (Kp) fig_list_step(&Kp->L, dt); }
static void side_draw(const fig_xf_t *f, float a) { if (Kp) fig_list_draw(&Kp->L, f, a); }
static void side_press(float x, float y, bool d) { if (Kp) fig_list_press(&Kp->L, x, y, d); }
static void side_tap(float x, float y)
{
    int i = Kp ? fig_list_hit(&Kp->L, x, y) : -1;
    if (i < 2 || i >= Kp->L.n) return;
    fig_sfx(FIG_SFX_CLICK);
    const fig_app_t *a = Kp->b[i].ctx;                   // (none: quick settings)
    fig__side_app_set(a ? a->id : "-");
    side_fill();
}
static bool side_drag(int p, int axis, float dx, float dy, float v) { return Kp ? fig_list_drag(&Kp->L, p, axis, dy) : false; }
const fig_screen_t FIG_SCREEN_SIDE = { .name = "side button", .time = true, .enter = side_enter, .step = side_step, .draw = side_draw,
                                       .press = side_press, .tap = side_tap, .drag = side_drag };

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
    if (c.state == FIG_CARD_READY && c.total) snprintf(out, n, "%s free of %s", left, all);
    else if (c.state == FIG_CARD_READY) snprintf(out, n, "%s", all);
    else snprintf(out, n, "%s", c.state == FIG_CARD_UNREADABLE ? "Can\xE2\x80\x99t be read" : c.state == FIG_CARD_NONE ? "No card" : "microSD");
}
static void card_fill(void)
{
    fig_card_t c;
    fig_card(&c);
    memset(Qp->kind, 0, sizeof Qp->kind);
    Qp->head = "Memory card";
    if (cardAsk) snprintf(Qp->sub[1], sizeof Qp->sub[1], "Looking at the card");
    else card_line(Qp->sub[1], sizeof Qp->sub[1]);
    snprintf(Qp->sub[2], sizeof Qp->sub[2], "%s", c.state == FIG_CARD_READY && c.name[0] ? c.name : "microSD");    // (row 2 has none: the name's place)
    Qp->b[1] = (fig_button_t){ .icon = FIG_ICON_SD_CARD, .label = Qp->sub[2], .sub = Qp->sub[1] };
    Qp->b[2] = (fig_button_t){ .icon = FIG_ICON_REFRESH, .label = "Look again" };
    Qp->kind[3] = 2;
    Qp->b[3].label = c.state == FIG_CARD_UNREADABLE ? "figOS reads FAT32 cards. A computer can format this one, which erases it."
                     : c.state == FIG_CARD_READY ? "Before you take it out, wait 20 seconds after it was last used." : "Put a microSD card in the slot. figOS reads FAT32.";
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
