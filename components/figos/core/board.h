// The Waveshare ESP32-S3-Touch-AMOLED-1.75C: round 466 px CO5300 AMOLED, CST9217 touch, ES8311 speaker and ES7210
// two mics, QMI8658 motion sensor, AXP2101 battery chip. The top button (PWR) reaches GPIO3 through an inverter; the
// bottom one is BOOT (GPIO0). Pins and drivers come from Waveshare's BSP; what Meta's Muse Gadget SDK learnt on this
// board (board_waveshare_s3_175c.c, Apache-2.0) is noted where it's used.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "esp_codec_dev.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_types.h"

void board_init(void);

/// What the board has (design/os/multi-size.md section 3.6): BOARD_CAP_* bits, known once board_init has run. A
/// missing part is a normal state, never an error.
enum {
    BOARD_CAP_TOUCH = 1 << 0, BOARD_CAP_TOP = 1 << 1, BOARD_CAP_BOTTOM = 1 << 2, BOARD_CAP_KNOB = 1 << 3,
    BOARD_CAP_IMU = 1 << 4, BOARD_CAP_SPEAKER = 1 << 5, BOARD_CAP_MIC = 1 << 6, BOARD_CAP_BATTERY = 1 << 7,
    BOARD_CAP_POWER_OFF = 1 << 8, BOARD_CAP_LEDS = 1 << 9, BOARD_CAP_TE = 1 << 10,
    BOARD_CAP_EMISSIVE = 1 << 11,   // black pixels are off (AMOLED); an LCD's backlight lights black too
    BOARD_CAP_SIDE = 1 << 12,       // a third button (board_side)
    BOARD_CAP_CARD = 1 << 13,       // a microSD slot (board_card_*)
    BOARD_CAP_RADIO = 1 << 14,      // an IEEE 802.15.4 radio: Zigbee's and Thread's (core/radio.c)
};
uint32_t board_caps(void);
/// Where the side buttons sit round the glass, degrees clockwise from 12 o'clock (the 1.75C, measured on the board):
/// the tour's hint arcs and the simulator's bezel draw them there. A board whose one button is the knob has none.
#if FIG_BOARD_WS_C6_216                 // all three on its top edge, from the screen's side: BOOT, PWR, IO10
#define BOARD_BTN_TOP_DEG 0.0f
#define BOARD_BTN_BOTTOM_DEG 333.0f
#define BOARD_BTN_SIDE_DEG 27.0f
#else
#define BOARD_BTN_TOP_DEG 48.0f
#define BOARD_BTN_BOTTOM_DEG 128.0f
#endif
#if FIG_BOARD_WS_C6_216 || defined HOST
#define BOARD_HAS_CARD 1                // the code for a microSD slot and for an 802.15.4 radio is in the build (the
#define BOARD_HAS_RADIO 1               // simulator's always is; whether they're there: board_caps)
#endif
#if FIG_BOARD_WS_C6_216
#define BOARD_HAS_RTC 1                 // a clock chip that counts on with everything else off, while its supply lasts
/// Its time (UTC seconds), only when figOS set it and it hasn't stopped since; and setting it.
bool board_rtc_get(int64_t *epoch);
bool board_rtc_set(int64_t epoch);
#endif
/// The board's name, as Settings › About shows it.
const char *board_name(void);
/// The knob (a rotary encoder): detents turned since the last call, clockwise positive; 0 without one.
int board_knob_take(void);
/// The knob's own press (the CrowPanel's knob is also a button; the OS reads it as the top button: board_top).
bool board_knob_pressed(void);
/// The LEDs (the CrowPanel's ring of WS2812 under the glass): how many, and their colours (n × RGB, 8 bits each).
int board_led_count(void);
void board_leds(const uint8_t *rgb, int n);
/// The board's I2C bus (an i2c_master_bus_handle_t; the console's `i2c` scan)
void *board_i2c(void);
/// Wait until everything sent to the panel has gone (gfx.c's last band).
void board_lcd_sync(void);
/// GFX_BANDS boards: rgb ((x1 − x0) × (y1 − y0) × 3 bytes, DMA memory) starts on its way to the panel once what was given
/// before has gone; it must stay as it is until the next call (or board_lcd_sync) returns. Even windows.
void board_lcd_write(int x0, int y0, int x1, int y1, const uint8_t *rgb);
/// The panel's QSPI clock in MHz (setting "pclk").
extern int board_pclk_mhz;

esp_lcd_panel_handle_t board_lcd(void);
esp_lcd_panel_io_handle_t board_lcd_io(void);
void board_brightness(int pct);
/// The panel asleep (dark, touch still answering) or awake.
void board_screen(bool on);

/// The panel's tearing-effect line (GPIO 13 on this board, found by probing: high for ~0.6 ms of vertical blanking at
/// the start of each refresh, every ~16.8 ms). The count of rising edges so far, and the time of the last (us).
uint32_t board_te_count(int64_t *t_rise);
/// Wait until the count reaches n (one waiter: the frame loop, woken by a task notification); false after timeout_ms
/// (the panel asleep).
bool board_te_wait(int waiter, uint32_t n, int timeout_ms);
/// The refresh period measured from the edges (us), 0 until known.
int board_te_period_us(void);

/// The AXP2101's 10 s PWR-hold power-off (REG 22H bit 1): on during boot, off once the OS runs (the PWR key is the
/// top button, the apps').
void board_pmu_longpress(bool on);
/// fig_run's first line: the PMU's 10 s power-off on, before anything else of the boot (board.c).
void board_pmu_guard(void);
/// Everything off through the AXP2101 (its software power-off, REG 10H bit 0); the PWR key turns the board back on.
void board_power_off(void);

/// One finger, in pixels; false when nothing touches.
bool board_touch(int *x, int *y);

/// The top button (talk) and the bottom one, held now.
bool board_top(void);
bool board_bottom(void);
/// A third button, on a board with BOARD_CAP_SIDE (the Waveshare C6 2.16).
bool board_side(void);
/// The microSD slot (BOARD_CAP_CARD; core/files.c calls these from its task): the card mounted at a path, its name and
/// size: 0, 1 (a card with no FAT file system), or -1 (no card). And its space, which reads its whole table.
int board_card_mount(const char *at, char name[8], uint64_t *bytes);
void board_card_unmount(const char *at);
bool board_card_space(const char *at, uint64_t *total, uint64_t *left);

/// Acceleration in g, gravity included (the chip's axes; on only while the IMU service runs: imu.h).
bool board_accel(float *ax, float *ay, float *az);
/// The QMI8658's acceleration (g) and rotation (°/s), the chip's axes; false when it can't be read.
bool board_imu_read(float a[3], float g[3]);
/// Accelerometer and gyro powered on (the chip's low-pass filters on) or off (imu.c: off while no app uses them).
void board_imu_power(bool on);
bool board_imu_present(void);

/// Battery percent (-1 when unknown), whether USB power is in, and whether it's charging.
int board_battery(bool *usb, bool *charging);
/// The battery's voltage in mV (the AXP2101's ADC; 0 when unknown).
int board_battery_mv(void);

/// The screen off: the buttons' and the touch controller's lines armed as wake sources (a level interrupt each, and a
/// light-sleep wake), each calling pm.c's pm__input_isr. Returns how many were left unarmed because they're active
/// now (held), plus one while console input is being played: then the caller polls.
int board_wake_arm(void);
void board_wake_disarm(void);

esp_codec_dev_handle_t board_speaker(void);
esp_codec_dev_handle_t board_mic(void);
