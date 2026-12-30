// The Waveshare ESP32-C6-Touch-AMOLED-2.16 (FIGOS_BOARD=waveshare-c6-amoled-2.16): an ESP32-C6 (one RISC-V core at
// 160 MHz, no FPU, 512 KB of RAM and no PSRAM), 16 MB of flash, a square 480 × 480 CO5300 AMOLED on QSPI, a CST9217
// touch controller, an ES8311 speaker codec (and an ES7210 for two mics, which nothing here uses), a QMI8658 motion sensor, a PCF85063 clock,
// an AXP2101 battery chip, a microSD slot and three buttons. design/os/esp32-c6.md has the whole story.
//
// Pins (Waveshare's schematic, checked on the board 2026-12-24):
//   I2C    SCL 7, SDA 8: ES8311 0x18, AXP2101 0x34, ES7210 0x40, PCF85063 0x51, CST9217 0x5A, QMI8658 0x6B
//   panel  SPI2: CLK 0, D0-D3 1/2/3/4, CS 15; its reset is the AXP2101's ALDO3 rail; the tearing-effect line only
//          reaches a test point
//   touch  RST 11, INT 5 (low while it has a report)
//   I2S    MCLK 19, BCLK 20, LRCK 22, DOUT 23 (to the ES8311), DIN 21 (from the ES7210); ALDO1 feeds the codecs,
//          ALDO2 switches the amplifier
//   microSD  CLK 0 and MOSI 1 (the panel's), MISO 2, CS 6
//   buttons  PWR (the PMU's key, mirrored on GPIO 18, high when pressed), BOOT GPIO 9 and GPIO 10 (low when pressed)
//   QMI8658  INT1 16, INT2 17
#include "fig_os.h"
#include "board.h"

#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/i2s_std.h"
#include "driver/sdspi_host.h"
#include "driver/spi_master.h"
#include "esp_codec_dev.h"
#include "esp_codec_dev_defaults.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_sleep.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_vfs_fat.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "gfx.h"
#include "hal/gpio_ll.h"
#include "inject.h"
#include "sdmmc_cmd.h"
#include "settings.h"
#include "soc/gpio_struct.h"

static const char *TAG = "board";

#define PIN_SCL GPIO_NUM_7
#define PIN_SDA GPIO_NUM_8
#define PIN_LCD_CLK GPIO_NUM_0
#define PIN_LCD_D0 GPIO_NUM_1
#define PIN_LCD_D1 GPIO_NUM_2
#define PIN_LCD_D2 GPIO_NUM_3
#define PIN_LCD_D3 GPIO_NUM_4
#define PIN_LCD_CS GPIO_NUM_15
#define PIN_TP_RST GPIO_NUM_11
#define PIN_TP_INT GPIO_NUM_5
#define PIN_PWR GPIO_NUM_18
#define PIN_BOOT GPIO_NUM_9
#define PIN_SIDE GPIO_NUM_10
#define PIN_SD_CS GPIO_NUM_6
#define PIN_MCLK GPIO_NUM_19
#define PIN_BCLK GPIO_NUM_20
#define PIN_LRCK GPIO_NUM_22
#define PIN_DOUT GPIO_NUM_23
#define PIN_DIN GPIO_NUM_21

int board_pclk_mhz;

static i2c_master_bus_handle_t bus;
static i2c_master_dev_handle_t pmu, tp, imu, rtc;
static spi_device_handle_t lcd;
static esp_codec_dev_handle_t spk;

static esp_err_t reg_write(i2c_master_dev_handle_t d, uint8_t reg, uint8_t v)
{
    uint8_t b[2] = { reg, v };
    return i2c_master_transmit(d, b, 2, 50);
}
static esp_err_t reg_read(i2c_master_dev_handle_t d, uint8_t reg, uint8_t *out, size_t n)
{
    return i2c_master_transmit_receive(d, &reg, 1, out, n, 50);
}

static bool i2c_up(void)
{
    if (bus) return true;
    const i2c_master_bus_config_t bc = { .i2c_port = I2C_NUM_0, .sda_io_num = PIN_SDA, .scl_io_num = PIN_SCL,
                                         .clk_source = I2C_CLK_SRC_DEFAULT, .glitch_ignore_cnt = 7,
                                         .flags.enable_internal_pullup = true };
    esp_err_t e = i2c_new_master_bus(&bc, &bus);
    if (e != ESP_OK) { ESP_LOGE(TAG, "no I2C bus: %s", esp_err_to_name(e)); bus = NULL; }
    return bus != NULL;
}
/// Whether something answers there. A reset in the middle of a reading (a flash, a crash) leaves a chip holding SDA down, waiting for
/// clocks that don't come: that is a time-out, not an empty address, so it's given them (the reset's nine) and asked again.
static bool i2c_there(int addr)
{
    esp_err_t e = i2c_master_probe(bus, addr, 50);
    for (int i = 0; i < 4 && e != ESP_OK && e != ESP_ERR_NOT_FOUND; i++) {
        i2c_master_bus_reset(bus);
        vTaskDelay(pdMS_TO_TICKS(5) + 1);
        e = i2c_master_probe(bus, addr, 50);
        ESP_LOGW(TAG, "the I2C bus was held (0x%02x): %s", addr, e == ESP_OK ? "let go" : esp_err_to_name(e));
    }
    return e == ESP_OK;
}
static i2c_master_dev_handle_t i2c_dev(int addr)
{
    if (!bus || !i2c_there(addr)) return NULL;
    const i2c_device_config_t c = { .dev_addr_length = I2C_ADDR_BIT_LEN_7, .device_address = addr, .scl_speed_hz = 400000 };
    i2c_master_dev_handle_t h = NULL;
    return i2c_master_bus_add_device(bus, &c, &h) == ESP_OK ? h : NULL;
}
void *board_i2c(void) { return bus; }

// ----- the AXP2101 (board.c says why each of these; the same chip and the same rules) -----

#define PMU_LDO_EN 0x90                    // REG 90H, the LDOs' switches
#define LDO_CODECS 0x01                    // ALDO1
#define LDO_AMP 0x02                       // ALDO2
#define LDO_LCD_RESET 0x04                 // ALDO3

static void pmu_bits(uint8_t reg, uint8_t mask, uint8_t want)
{
    uint8_t v = 0;
    if (!pmu || reg_read(pmu, reg, &v, 1) != ESP_OK || (v & mask) == want) return;
    reg_write(pmu, reg, (v & ~mask) | want);
}

void board_pmu_longpress(bool on)
{
    uint8_t v = 0, now = 0xFF;
    if (!pmu || reg_read(pmu, 0x22, &v, 1) != ESP_OK) return;
    reg_write(pmu, 0x22, on ? (v | 0x02) : (v & ~0x02));
    reg_read(pmu, 0x22, &now, 1);
    ESP_LOGI(TAG, "AXP2101 PWR long-press (10 s) power-off %s (REG 22H 0x%02x -> 0x%02x)", now & 0x02 ? "on" : "off", v, now);
}
static void pmu_longpress_on(void) { board_pmu_longpress(true); }

/// The first thing at every boot: the 10 s PWR power-off on, so any hang after this can be turned off by hand.
void board_pmu_guard(void)
{
    if (!i2c_up()) return;
    pmu = i2c_dev(0x34);
    if (!pmu) { ESP_LOGW(TAG, "no AXP2101"); return; }
    pmu_bits(0x27, 0x0C, 0x0C);                                    // OFFLEVEL 10 s
    board_pmu_longpress(true);
}

static void pmu_init(void)
{
    if (!pmu) return;
    pmu_bits(0x18, 0x09, 0x08);                                    // its watchdog off, the gauge on
    esp_register_shutdown_handler(pmu_longpress_on);
    for (int i = 0; i < 3; i++) { reg_write(pmu, 0x40 + i, 0); reg_write(pmu, 0x48 + i, 0xFF); }   // nothing reads its IRQs
    pmu_bits(0x30, 0x01, 0x01);                                    // the battery's voltage measured
    pmu_bits(PMU_LDO_EN, LDO_CODECS, LDO_CODECS);
    pmu_bits(PMU_LDO_EN, LDO_AMP, 0);                              // the amplifier off until a sound opens the speaker
}

int board_battery(bool *usb, bool *charging)
{
    if (charging) *charging = false;
    if (!pmu) { if (usb) *usb = true; return -1; }
    uint8_t st[2] = { 0, 0 }, pct = 0;
    reg_read(pmu, 0x00, st, 2);
    if (usb) *usb = st[0] & 0x20;                                  // VBUS good
    if (!(st[0] & 0x08)) return -1;                                // no battery
    if (charging) *charging = ((st[1] >> 5) & 3) == 1;
    reg_read(pmu, 0xA4, &pct, 1);
    return pct <= 100 ? pct : -1;
}
int board_battery_mv(void)
{
    uint8_t b[2];
    if (!pmu || reg_read(pmu, 0x34, b, 2) != ESP_OK) return 0;
    return ((b[0] & 0x3F) << 8) | b[1];
}

void board_power_off(void)
{
    ESP_LOGW(TAG, "power off (AXP2101)");
    vTaskDelay(pdMS_TO_TICKS(50));                                 // the log line out first
    uint8_t v = 0;
    if (pmu && reg_read(pmu, 0x10, &v, 1) == ESP_OK) reg_write(pmu, 0x10, v | 0x01);
    else ESP_LOGE(TAG, "power off: the AXP2101 doesn't answer, nothing written");
    vTaskDelay(pdMS_TO_TICKS(500));
    ESP_LOGW(TAG, "still on after the power-off (USB power holds the rails up?)");
}

// ----- the panel: a CO5300 on QSPI, RGB888 (gfx_bands.c rasterises in that; no dither, no RGB565) -----
//
// A command is 0x02, then its number as the middle byte of a 24-bit address, its parameters on one line; pixels are
// 0x32 with 0x2C there, on four lines. Windows start and end on even pixels.

static volatile int64_t busyUs;            // (the frame log's: time spent waiting for the wire)
int64_t board_lcd_wait_us(void) { int64_t t = busyUs; busyUs = 0; return t; }

static void lcd_cmd(uint8_t c, const uint8_t *p, int n)
{
    spi_transaction_ext_t t = { .base = { .flags = SPI_TRANS_VARIABLE_CMD | SPI_TRANS_VARIABLE_ADDR, .cmd = 0x02,
                                          .addr = (uint32_t)c << 8, .length = n * 8, .tx_buffer = n ? p : NULL },
                                .command_bits = 8, .address_bits = 24 };
    if (n && n <= 4) { t.base.flags |= SPI_TRANS_USE_TXDATA; memcpy(t.base.tx_data, p, n); }
    esp_err_t e = spi_device_polling_transmit(lcd, &t.base);
    if (e != ESP_OK) ESP_LOGE(TAG, "panel command %02x: %s", c, esp_err_to_name(e));
}

static spi_transaction_ext_t px;           // the pixels on their way (the driver keeps a pointer to it)
static bool sending;

void board_lcd_sync(void)
{
    if (!sending) return;
    int64_t t0 = esp_timer_get_time();
    spi_transaction_t *done;
    spi_device_get_trans_result(lcd, &done, portMAX_DELAY);
    sending = false;
    busyUs += esp_timer_get_time() - t0;
}

void board_lcd_write(int x0, int y0, int x1, int y1, const uint8_t *rgb)
{
    if (!lcd) return;
    board_lcd_sync();
    static int wx0 = -1, wx1, wy0 = -1, wy1;   // the window the panel has now: only what changed is sent
    if (x0 != wx0 || x1 != wx1) {
        const uint8_t a[4] = { x0 >> 8, x0, (x1 - 1) >> 8, x1 - 1 };
        lcd_cmd(0x2A, a, 4);
        wx0 = x0; wx1 = x1;
    }
    if (y0 != wy0 || y1 != wy1) {
        const uint8_t b[4] = { y0 >> 8, y0, (y1 - 1) >> 8, y1 - 1 };
        lcd_cmd(0x2B, b, 4);
        wy0 = y0; wy1 = y1;
    }
    px = (spi_transaction_ext_t){ .base = { .flags = SPI_TRANS_VARIABLE_CMD | SPI_TRANS_VARIABLE_ADDR | SPI_TRANS_MODE_QIO,
                                            .cmd = 0x32, .addr = 0x2C00, .length = (size_t)(x1 - x0) * (y1 - y0) * 24,
                                            .tx_buffer = rgb },
                                  .command_bits = 8, .address_bits = 24 };
    esp_err_t e = spi_device_queue_trans(lcd, &px.base, portMAX_DELAY);
    if (e == ESP_OK) sending = true;
    else ESP_LOGE(TAG, "panel pixels: %s", esp_err_to_name(e));
}

// ----- the microSD card, on the panel's own wires (the C6 has one SPI port for both): its CS is GPIO6, its clock, MOSI
// and MISO are the panel's clock, D0 and D1. The SPI driver gives the bus to one of them at a time, a command each. -----

/// A card powers up in its SD mode, where it listens to the clock and command lines, which here carry the panel's
/// pixels, and could answer over them. CMD0 with its CS low puts it in SPI mode: deaf until its CS goes low again. So this
/// comes before the first word to the panel.
static void card_quiet(void)
{
    spi_device_handle_t d;
    const spi_device_interface_config_t c = { .clock_speed_hz = 400000, .spics_io_num = -1, .queue_size = 1 };
    if (spi_bus_add_device(SPI2_HOST, &c, &d) != ESP_OK) return;
    gpio_pullup_en(PIN_LCD_D1);                                    // (its answers, with no card in the slot)
    WORD_ALIGNED_ATTR uint8_t out[16], in[16];
    memset(out, 0xFF, sizeof out);
    spi_transaction_t t = { .length = 8 * sizeof out, .tx_buffer = out, .rx_buffer = in };
    gpio_set_level(PIN_SD_CS, 1);
    spi_device_polling_transmit(d, &t);                            // 128 clocks with its CS high, as the standard asks (74)
    bool there = false;
    for (int i = 0; i < 3 && !there; i++) {
        const uint8_t CMD0[6] = { 0x40, 0, 0, 0, 0, 0x95 };
        memset(out, 0xFF, sizeof out);
        memcpy(out, CMD0, sizeof CMD0);
        gpio_set_level(PIN_SD_CS, 0);
        spi_device_polling_transmit(d, &t);
        gpio_set_level(PIN_SD_CS, 1);
        for (int k = 7; k < (int)sizeof in; k++) there |= in[k] == 0x01;
    }
    spi_bus_remove_device(d);
    ESP_LOGI(TAG, "microSD: %s", there ? "a card" : "no card");
}

static sdmmc_card_t *sdCard;
static void card_cs_rest(void)                                     // (the SD driver lets go of the pin when it's done)
{
    const gpio_config_t g = { .pin_bit_mask = BIT64(PIN_SD_CS), .mode = GPIO_MODE_OUTPUT };
    gpio_set_level(PIN_SD_CS, 1);
    gpio_config(&g);
}
int board_card_mount(const char *at, char name[8], uint64_t *bytes)
{
    esp_log_level_set("vfs_fat_sdmmc", ESP_LOG_NONE);              // (an empty slot is no error)
    esp_log_level_set("sdmmc_sd", ESP_LOG_NONE);
    sdmmc_host_t host = SDSPI_HOST_DEFAULT();
    host.slot = SPI2_HOST;
    sdspi_device_config_t dev = SDSPI_DEVICE_CONFIG_DEFAULT();
    dev.host_id = SPI2_HOST; dev.gpio_cs = PIN_SD_CS;
    const esp_vfs_fat_sdmmc_mount_config_t mc = { .max_files = 2, .allocation_unit_size = 16 * 1024 };
    const esp_err_t e = esp_vfs_fat_sdspi_mount(at, &host, &dev, &mc, &sdCard);
    if (e != ESP_OK) {
        sdCard = NULL;
        card_cs_rest();
        ESP_LOGI(TAG, "microSD: %s", esp_err_to_name(e));
        return e == ESP_FAIL ? 1 : -1;                             // (ESP_FAIL: a card that answered, with no FAT on it)
    }
    snprintf(name, 8, "%.7s", sdCard->cid.name);
    *bytes = (uint64_t)sdCard->csd.capacity * sdCard->csd.sector_size;
    return 0;
}
void board_card_unmount(const char *at)
{
    if (sdCard) esp_vfs_fat_sdcard_unmount(at, sdCard);
    sdCard = NULL;
    card_cs_rest();
}
bool board_card_space(const char *at, uint64_t *total, uint64_t *left) { return esp_vfs_fat_info(at, total, left) == ESP_OK; }

static void panel_new(void)
{
    char v[8] = "";
    board_pclk_mhz = settings_get("pclk", v, sizeof v) ? atoi(v) : 80;
    if (board_pclk_mhz < 10 || board_pclk_mhz > 80) board_pclk_mhz = 80;
    const spi_bus_config_t bc = { .sclk_io_num = PIN_LCD_CLK, .data0_io_num = PIN_LCD_D0, .data1_io_num = PIN_LCD_D1,
                                  .data2_io_num = PIN_LCD_D2, .data3_io_num = PIN_LCD_D3,
                                  .max_transfer_sz = 32 * 1024, .flags = SPICOMMON_BUSFLAG_QUAD };
    ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &bc, SPI_DMA_CH_AUTO));
    card_quiet();
    const spi_device_interface_config_t dc = { .mode = 0, .clock_speed_hz = board_pclk_mhz * 1000 * 1000,
                                               .spics_io_num = PIN_LCD_CS, .queue_size = 1, .flags = SPI_DEVICE_HALFDUPLEX };
    ESP_ERROR_CHECK(spi_bus_add_device(SPI2_HOST, &dc, &lcd));
    // its reset: the ALDO3 rail off and on
    pmu_bits(PMU_LDO_EN, LDO_LCD_RESET, 0);
    vTaskDelay(pdMS_TO_TICKS(100));
    pmu_bits(PMU_LDO_EN, LDO_LCD_RESET, LDO_LCD_RESET);
    vTaskDelay(pdMS_TO_TICKS(100));
    // Waveshare's sequence for this glass: 0x3A 0x77 RGB888, 0x36 0x30 its orientation, 0x53 0x20 brightness control on
    static const struct { uint8_t c, n, d; uint16_t ms; } INIT[] = {
        { 0x11, 0, 0, 600 }, { 0xFE, 1, 0x20, 0 }, { 0x19, 1, 0x10, 0 }, { 0x1C, 1, 0xA0, 0 }, { 0xFE, 1, 0x00, 0 },
        { 0xC4, 1, 0x80, 0 }, { 0x3A, 1, 0x77, 0 }, { 0x35, 1, 0x00, 0 }, { 0x36, 1, 0x30, 0 }, { 0x53, 1, 0x20, 0 },
        { 0x51, 1, 0x00, 0 }, { 0x63, 1, 0xFF, 0 } };
    for (int i = 0; i < (int)(sizeof INIT / sizeof INIT[0]); i++) {
        lcd_cmd(INIT[i].c, &INIT[i].d, INIT[i].n);
        if (INIT[i].ms) vTaskDelay(pdMS_TO_TICKS(INIT[i].ms));
    }
    // black before it lights (its memory holds noise after power-up)
    uint8_t *row = heap_caps_calloc(1, FIG_W * 8 * 3, MALLOC_CAP_DMA);
    if (row) {
        for (int y = 0; y < FIG_H; y += 8) board_lcd_write(0, y, FIG_W, y + 8, row);
        board_lcd_sync();
        free(row);
    }
    lcd_cmd(0x29, NULL, 0);
    int khz = 0;
    spi_device_get_actual_freq(lcd, &khz);
    ESP_LOGI(TAG, "CO5300 on QSPI at %d MHz", khz / 1000);
}

esp_lcd_panel_handle_t board_lcd(void) { return NULL; }            // (no esp_lcd driver: board_lcd_write)
esp_lcd_panel_io_handle_t board_lcd_io(void) { return NULL; }

void board_brightness(int pct)
{
    uint8_t level = pct * 255 / 100;
    board_lcd_sync();
    lcd_cmd(0x51, &level, 1);
}
void board_screen(bool on)
{
    board_lcd_sync();
    lcd_cmd(on ? 0x11 : 0x10, NULL, 0);
    if (on) vTaskDelay(pdMS_TO_TICKS(5));
}

// no tearing-effect line: the frame loop runs on its own clock (os.c)
uint32_t board_te_count(int64_t *t_rise) { if (t_rise) *t_rise = 0; return 0; }
bool board_te_wait(int waiter, uint32_t n, int timeout_ms) { (void)waiter; (void)n; (void)timeout_ms; return false; }
int board_te_period_us(void) { return 0; }

// ----- touch: the CST9217 -----

static void touch_init(void)
{
    gpio_set_level(PIN_TP_RST, 1);
    const gpio_config_t o = { .pin_bit_mask = BIT64(PIN_TP_RST), .mode = GPIO_MODE_OUTPUT };
    gpio_config(&o);
    const gpio_config_t in = { .pin_bit_mask = BIT64(PIN_TP_INT), .mode = GPIO_MODE_INPUT, .pull_up_en = GPIO_PULLUP_ENABLE };
    gpio_config(&in);
    gpio_set_level(PIN_TP_RST, 0); vTaskDelay(pdMS_TO_TICKS(20));
    gpio_set_level(PIN_TP_RST, 1); vTaskDelay(pdMS_TO_TICKS(100));
    tp = i2c_dev(0x5A);
    if (!tp) ESP_LOGW(TAG, "no CST9217: no touch");
}

/// One finger. A report is ten bytes from 0xD000: the finger's id and event (6: down) in the first, its place in
/// twelve bits each, how many fingers in the sixth and 0xAB in the seventh.
static bool touch_read(int *x, int *y)
{
    static int errs;
    if (!tp) return false;
    static const uint8_t REG[2] = { 0xD0, 0x00 };
    uint8_t d[10] = { 0 };
    esp_err_t e = i2c_master_transmit_receive(tp, REG, 2, d, sizeof d, 20);
    if (e != ESP_OK) { if (errs++ == 0) ESP_LOGW(TAG, "touch: %s", esp_err_to_name(e)); return false; }
    errs = 0;
    if (d[6] != 0xAB || !(d[5] & 0x7F) || (d[0] & 0x0F) != 0x06) return false;
    int rx = (d[2] << 4) | (d[3] & 0x0F), ry = (d[1] << 4) | (d[3] >> 4);
    rx = FIG_W - rx;                                               // the chip counts from the right
    *x = rx < 0 ? 0 : rx > FIG_W - 1 ? FIG_W - 1 : rx;
    *y = ry > FIG_H - 1 ? FIG_H - 1 : ry;
    return true;
}

bool board_touch(int *x, int *y)
{
    int k = inject_touch(x, y);
    return k >= 0 ? k > 0 : touch_read(x, y);
}

// ----- the buttons, all three on the top edge: PWR is the top button (home, an app's own), BOOT the bottom one (the
// devices; held, the power menu), and the third the side button (board_side) -----

static void buttons_init(void)
{
    const gpio_config_t g = { .pin_bit_mask = BIT64(PIN_BOOT) | BIT64(PIN_SIDE), .mode = GPIO_MODE_INPUT, .pull_up_en = GPIO_PULLUP_ENABLE };
    gpio_config(&g);
    const gpio_config_t p = { .pin_bit_mask = BIT64(PIN_PWR), .mode = GPIO_MODE_INPUT };
    gpio_config(&p);
}
bool board_top(void)
{
    static bool armed;                                             // held from switching it on: not a press until let go
    bool down = gpio_get_level(PIN_PWR) == 1;
    if (!down) armed = true;
    return (armed && down) || inject_button(INJ_TOP);
}
bool board_bottom(void) { return gpio_get_level(PIN_BOOT) == 0 || inject_button(INJ_BOTTOM); }
bool board_side(void) { return gpio_get_level(PIN_SIDE) == 0 || inject_button(INJ_SIDE); }

// ----- the QMI8658 -----

static void imu_init(void)
{
    imu = i2c_dev(0x6B);
    uint8_t who = 0;
    if (!imu || reg_read(imu, 0x00, &who, 1) != ESP_OK || who != 0x05) { ESP_LOGW(TAG, "no QMI8658 (who-am-I 0x%02x)", who); imu = NULL; return; }
    reg_write(imu, 0x60, 0xB0);                                    // soft reset
    vTaskDelay(pdMS_TO_TICKS(20));
    reg_write(imu, 0x02, 0x60);                                    // register auto-increment, little-endian
    reg_write(imu, 0x03, 0x15);                                    // ±4 g, 250 Hz
    reg_write(imu, 0x04, 0x75);                                    // ±2048 °/s, 250 Hz
    reg_write(imu, 0x08, 0x00);                                    // both off until an app starts the IMU service
}
bool board_imu_read(float a[3], float g[3])
{
    uint8_t b[12];
    if (!imu || reg_read(imu, 0x35, b, 12) != ESP_OK) return false;
    const float ka = 4.0f / 32768.0f, kg = 2048.0f / 32768.0f;
    for (int i = 0; i < 3; i++) {
        a[i] = (int16_t)(b[2 * i] | b[2 * i + 1] << 8) * ka;
        g[i] = (int16_t)(b[6 + 2 * i] | b[7 + 2 * i] << 8) * kg;
    }
    return true;
}
bool board_accel(float *ax, float *ay, float *az)
{
    float a[3], g[3];
    if (!board_imu_read(a, g)) return false;
    *ax = a[0]; *ay = a[1]; *az = a[2];
    return true;
}
void board_imu_power(bool on)
{
    if (!imu) return;
    if (on) reg_write(imu, 0x06, 0x77);                            // its own low-pass filters
    reg_write(imu, 0x08, on ? 0x03 : 0x00);
}
bool board_imu_present(void) { return imu != NULL; }

// ----- the PCF85063: UTC in its registers, and a mark in its byte of RAM that figOS set it (the chip arrives with some
// other time in it) -----

#define RTC_MARK 0xF1
static uint8_t bcd_of(int v) { return (uint8_t)(v / 10 << 4 | v % 10); }
static int of_bcd(uint8_t v) { return (v >> 4) * 10 + (v & 15); }
static bool rtc_open(void) { return rtc || (rtc = i2c_dev(0x51)) != NULL; }
/// Days since 1970 of a date (its year from March, so the leap day ends one).
static int64_t days_of(int y, int m, int d)
{
    if (m <= 2) { y--; m += 12; }
    return 365LL * y + y / 4 - y / 100 + y / 400 + (153 * (m - 3) + 2) / 5 + d - 719469;
}
bool board_rtc_get(int64_t *epoch)
{
    uint8_t r[8];                                                  // from 0x03: the RAM byte, seconds … years
    if (!rtc_open() || reg_read(rtc, 0x03, r, sizeof r) != ESP_OK) return false;
    if (r[0] != RTC_MARK || r[1] & 0x80) return false;             // (its top bit of the seconds: it stopped)
    const int y = 2000 + of_bcd(r[7]), m = of_bcd(r[6] & 0x1F), d = of_bcd(r[4] & 0x3F);
    if (m < 1 || m > 12 || d < 1 || d > 31) return false;
    *epoch = days_of(y, m, d) * 86400 + of_bcd(r[3] & 0x3F) * 3600 + of_bcd(r[2] & 0x7F) * 60 + of_bcd(r[1] & 0x7F);
    return true;
}
bool board_rtc_set(int64_t epoch)
{
    const time_t t = (time_t)epoch;
    struct tm tm;
    if (!rtc_open() || !gmtime_r(&t, &tm) || tm.tm_year < 100) return false;
    const uint8_t b[9] = { 0x03, RTC_MARK, bcd_of(tm.tm_sec), bcd_of(tm.tm_min), bcd_of(tm.tm_hour), bcd_of(tm.tm_mday),
                           (uint8_t)tm.tm_wday, bcd_of(tm.tm_mon + 1), bcd_of(tm.tm_year % 100) };
    // stopped while it's written, so it starts on the second; 24-hour, the 12.5 pF its crystal wants left as it was
    uint8_t c = 0;
    reg_read(rtc, 0x00, &c, 1);
    reg_write(rtc, 0x00, (c & ~0x02) | 0x20);
    const bool ok = i2c_master_transmit(rtc, b, sizeof b, 50) == ESP_OK;
    reg_write(rtc, 0x00, c & ~0x22);
    return ok;
}

// ----- sound: the ES8311 on an I2S port, 16 kHz stereo. The mics' ES7210 is left as it wakes: the hub records nothing -----

// the amplifier's switch is a rail of the PMU's: the codec driver's "PA pin", through a GPIO interface of our own
#define PA_PIN 100
static int pa_setup(int16_t gpio, audio_gpio_dir_t dir, audio_gpio_mode_t mode) { (void)gpio; (void)dir; (void)mode; return 0; }
static int pa_set(int16_t gpio, bool high) { if (gpio == PA_PIN) pmu_bits(PMU_LDO_EN, LDO_AMP, high ? LDO_AMP : 0); return 0; }
static bool pa_get(int16_t gpio) { (void)gpio; return false; }
static const audio_codec_gpio_if_t PA_IF = { .setup = pa_setup, .set = pa_set, .get = pa_get };

static void audio_new(void)
{
    i2s_chan_handle_t tx = NULL;
    // 4 × 160 frames: 40 ms, 2.5 KB (ESP-IDF's own 6 × 240 would be 5.8 KB; there is no PSRAM here)
    i2s_chan_config_t cc = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    cc.dma_desc_num = 4; cc.dma_frame_num = 160; cc.auto_clear = true;
    if (i2s_new_channel(&cc, &tx, NULL) != ESP_OK) { ESP_LOGE(TAG, "no I2S channel"); return; }
    const i2s_std_config_t sc = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(16000),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = { .mclk = PIN_MCLK, .bclk = PIN_BCLK, .ws = PIN_LRCK, .dout = PIN_DOUT, .din = I2S_GPIO_UNUSED } };
    if (i2s_channel_init_std_mode(tx, &sc) != ESP_OK) { ESP_LOGE(TAG, "I2S set-up failed"); return; }
    // (the codecs' driver stops a channel before it sets it up, also one that isn't running, and ESP-IDF logs that as an
    // error at each open; what really fails is said by who opens them, core/audio.c)
    esp_log_level_set("i2s_common", ESP_LOG_NONE);
    const audio_codec_i2s_cfg_t ic = { .port = I2S_NUM_0, .tx_handle = tx };
    const audio_codec_data_if_t *data = audio_codec_new_i2s_data(&ic);
    // (the codec library's I2C addresses are 8-bit)
    const audio_codec_i2c_cfg_t oc = { .port = I2C_NUM_0, .addr = 0x18 << 1, .bus_handle = bus };
    const audio_codec_ctrl_if_t *octl = audio_codec_new_i2c_ctrl(&oc);
    if (!data || !octl) { ESP_LOGE(TAG, "audio codec: no memory"); return; }
    es8311_codec_cfg_t es = { .codec_mode = ESP_CODEC_DEV_WORK_MODE_DAC, .ctrl_if = octl, .gpio_if = &PA_IF, .pa_pin = PA_PIN,
                              .use_mclk = true, .hw_gain = { .pa_voltage = 5.0f, .codec_dac_voltage = 3.3f } };
    esp_codec_dev_cfg_t od = { .dev_type = ESP_CODEC_DEV_TYPE_OUT, .codec_if = es8311_codec_new(&es), .data_if = data };
    if (od.codec_if) spk = esp_codec_dev_new(&od);
    if (!spk) ESP_LOGE(TAG, "the speaker's codec is missing");
}
esp_codec_dev_handle_t board_speaker(void) { return spk; }

// ----- what isn't on this board -----

int board_knob_take(void) { return 0; }
bool board_knob_pressed(void) { return false; }
int board_led_count(void) { return 0; }
void board_leds(const uint8_t *rgb, int n) { (void)rgb; (void)n; }

const char *board_name(void) { return "Waveshare ESP32-C6 Touch AMOLED 2.16\""; }
uint32_t board_caps(void)
{
    uint32_t c = BOARD_CAP_TOP | BOARD_CAP_BOTTOM | BOARD_CAP_SIDE | BOARD_CAP_EMISSIVE | BOARD_CAP_CARD | BOARD_CAP_RADIO;
    if (tp) c |= BOARD_CAP_TOUCH;
    if (imu) c |= BOARD_CAP_IMU;
    if (spk) c |= BOARD_CAP_SPEAKER;
    if (pmu) c |= BOARD_CAP_BATTERY | BOARD_CAP_POWER_OFF;
    return c;
}

// ----- the screen off: what wakes the frame loop (pm.c) -----
// The three buttons and the touch chip's INT line, each a level interrupt and a light-sleep wake source while the loop
// waits; its handler turns itself off (a level stays active while held), and the loop polls until it's back at rest.

extern void pm__input_isr(void);
static void IRAM_ATTR wake_isr(void *arg)
{
    gpio_ll_intr_disable(&GPIO, (uint32_t)(uintptr_t)arg);
    pm__input_isr();
}
static const struct { gpio_num_t pin; int active; } WAKE[] = { { PIN_PWR, 1 }, { PIN_BOOT, 0 }, { PIN_SIDE, 0 }, { PIN_TP_INT, 0 } };
#define NWAKE (int)(sizeof WAKE / sizeof WAKE[0])
static bool wakeReady;
static void wake_init(void)
{
    esp_err_t e = gpio_install_isr_service(ESP_INTR_FLAG_IRAM);
    if (e != ESP_OK && e != ESP_ERR_INVALID_STATE) { ESP_LOGW(TAG, "no GPIO interrupts: %s", esp_err_to_name(e)); return; }
    for (int i = 0; i < NWAKE; i++) {
        gpio_intr_disable(WAKE[i].pin);
        if (gpio_isr_handler_add(WAKE[i].pin, wake_isr, (void *)(uintptr_t)WAKE[i].pin) != ESP_OK) return;
    }
    static const gpio_num_t KEEP[] = { PIN_LCD_CLK, PIN_LCD_D0, PIN_LCD_D1, PIN_LCD_D2, PIN_LCD_D3, PIN_LCD_CS, PIN_TP_RST,
                                       PIN_SD_CS, PIN_SCL, PIN_SDA, PIN_MCLK, PIN_BCLK, PIN_LRCK, PIN_DOUT, PIN_DIN };
    for (int i = 0; i < (int)(sizeof KEEP / sizeof KEEP[0]); i++) gpio_sleep_sel_dis(KEEP[i]);
    wakeReady = true;
}
int board_wake_arm(void)
{
    int active = inject_active() ? 1 : 0;
    if (!wakeReady) return active + 1;
    for (int i = 0; i < NWAKE; i++) {
        if (gpio_get_level(WAKE[i].pin) == WAKE[i].active) { active++; continue; }
        gpio_wakeup_enable(WAKE[i].pin, WAKE[i].active ? GPIO_INTR_HIGH_LEVEL : GPIO_INTR_LOW_LEVEL);
        gpio_intr_enable(WAKE[i].pin);
    }
    return active;
}
void board_wake_disarm(void)
{
    if (!wakeReady) return;
    for (int i = 0; i < NWAKE; i++) { gpio_intr_disable(WAKE[i].pin); gpio_wakeup_disable(WAKE[i].pin); }
}

void board_init(void)
{
    if (!i2c_up()) return;
    if (!pmu) pmu = i2c_dev(0x34);
    // the SD card shares the panel's clock and data lines: its chip select high, or a card answers the panel's traffic
    gpio_set_level(PIN_SD_CS, 1);
    const gpio_config_t sd = { .pin_bit_mask = BIT64(PIN_SD_CS), .mode = GPIO_MODE_OUTPUT };
    gpio_config(&sd);
    pmu_init();
    buttons_init();
    panel_new();
    board_brightness(100);
    touch_init();
    imu_init();
    audio_new();
    wake_init();
    inject_register();
}
