// The IEEE 802.15.4 radio's scan (fig_radio.h) on ESP-IDF's driver, with no protocol stack: a task steps through the
// channels and ends. It shares the antenna with Wi-Fi (the coexistence arbiter gives each its turns), so a busy Wi-Fi
// makes it hear less, and it is Wi-Fi that a level mostly shows.
#include "fig_os.h"
#include "fig_radio.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "board.h"
#include "console.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "radio.h"

static const char *TAG = "radio";

static fig_radio_scan_t *shown;              // the frame loop's
static uint32_t shownVer;
static const fig_radio_scan_t NOTHING = { .level = { -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128 } };
const fig_radio_scan_t *fig_radio_last(void) { return shown ? shown : &NOTHING; }
uint32_t fig_radio_version(void) { return shownVer; }
const char *fig_radio_kind_name(int k) { return k == FIG_RADIO_ZIGBEE ? "Zigbee" : k == FIG_RADIO_THREAD ? "Thread" : TR("Other"); }

int fig_radio_best(void)
{
    if (!shown || !shown->at) return 0;
    int best = 0;
    float least = 1e9f;
    for (int i = 0; i < FIG_RADIO_CHANNELS; i++) {
        const int ch = FIG_RADIO_FIRST + i;
        float cost = shown->level[i] == FIG_RADIO_QUIET ? 40 : fmaxf(0, shown->level[i] + 90);      // dB over a quiet room
        for (int k = 0; k < shown->n; k++) {
            const int d = abs(shown->net[k].channel - ch);
            const float loud = fmaxf(0, shown->net[k].rssi + 95);
            if (d == 0) cost += 12 + loud * 0.6f; else if (d == 1) cost += loud * 0.1f;            // (O-QPSK leaks into the next)
        }
        if (ch == 26) cost += 25;                                                                  // (many devices can't use it, or only weakly)
        else if (ch != 15 && ch != 20 && ch != 25) cost += 6;                                      // (15, 20 and 25 fall between Wi-Fi's 1, 6 and 11)
        if (cost < least) { least = cost; best = ch; }
    }
    return best;
}

// ----- what a frame says -----

static int le16(const uint8_t *p) { return p[0] | p[1] << 8; }

/// A MAC frame (its header first, `n` bytes without the check sequence) heard on `channel`: the network it belongs to,
/// into `o`; src: a number for the device that sent it (0: it doesn't say). False: it names no network.
bool radio_parse(const uint8_t *f, int n, int channel, int rssi, fig_radio_net_t *o, uint16_t *src)
{
    if (n < 3) return false;
    const int fcf = le16(f), type = fcf & 7, dam = fcf >> 10 & 3, ver = fcf >> 12 & 3, sam = fcf >> 14 & 3;
    const bool secure = fcf & 8, same = fcf & 0x40, noSeq = ver == 2 && fcf & 0x100;
    if (type != 0 && type != 1 && type != 3) return false;                 // beacons, data and MAC commands
    int i = noSeq ? 2 : 3, pan = -1, span = -1;
    *src = 0;
    if (ver < 2) {
        if (dam) { if (i + 2 > n) return false; pan = le16(f + i); i += 2 + (dam == 3 ? 8 : 2); }
        if (sam) {
            if (!same || !dam) { if (i + 2 > n) return false; span = le16(f + i); i += 2; } else span = pan;
        }
    } else {
        // the 2015 frame's table: with an address on each side, its PAN ids are there once unless both are long
        const bool both = dam && sam, longs = dam == 3 && sam == 3;
        if (dam && !(longs && same) && !(!both && same)) { if (i + 2 > n) return false; pan = le16(f + i); i += 2; }
        else if (!dam && !sam && same) { if (i + 2 > n) return false; pan = le16(f + i); i += 2; }
        if (dam) i += dam == 3 ? 8 : 2;
        if (sam) {
            if ((both && !longs && !same) || (!dam && !same)) { if (i + 2 > n) return false; span = le16(f + i); i += 2; }
            else span = pan;
        }
    }
    if (sam) {
        if (i + (sam == 3 ? 8 : 2) > n) return false;
        *src = sam == 3 ? (uint16_t)(le16(f + i) ^ le16(f + i + 2) * 31 ^ le16(f + i + 4) * 7) | 1 : (uint16_t)le16(f + i);
        if (sam == 2 && *src == 0) *src = 0xFFFE;                          // (the coordinator's address is 0)
        i += sam == 3 ? 8 : 2;
    }
    if (span >= 0) pan = span;
    if (pan < 0 || pan == 0xFFFF) return false;
    memset(o, 0, sizeof *o);
    o->channel = (uint8_t)channel; o->pan = (uint16_t)pan; o->rssi = (int8_t)(rssi < -127 ? -127 : rssi > 20 ? 20 : rssi);
    if (type == 0 && ver < 2) {                                            // a beacon: superframe, GTS, pending addresses, payload
        // (a Zigbee device's beacon comes from its short address and says so in its payload; a Thread one's comes from its
        // long address, and today's have no payload)
        if (sam == 3) o->kind = FIG_RADIO_THREAD;
        if (i + 4 > n) return true;
        o->joinable = f[i + 1] & 0x80;
        i += 2;
        i += 1 + (f[i] & 7 ? 1 + 3 * (f[i] & 7) : 0);
        if (i >= n) return true;
        i += 1 + 2 * (f[i] & 7) + 8 * (f[i] >> 4 & 7);
        const uint8_t *p = f + i;
        const int m = n - i;
        if (m >= 15 && p[0] == 0) {                                        // Zigbee's: its extended PAN id from byte 3, the low byte first
            o->kind = FIG_RADIO_ZIGBEE; o->has_ext = true;
            for (int k = 0; k < 8; k++) o->ext[k] = p[10 - k];
        } else if (m >= 26 && p[0] == 3) {                                 // Thread's: a version, the network's name, its extended PAN id
            o->kind = FIG_RADIO_THREAD; o->has_ext = true;
            o->joinable = p[1] & 1;
            for (int k = 0; k < 16; k++) { const uint8_t c = p[2 + k]; o->name[k] = c == 0 || (c >= 32 && c != 127) ? (char)c : '?'; }
            memcpy(o->ext, p + 18, 8);
        }
    } else if (type == 1) {                                                // data: Thread secures its frames in the MAC, Zigbee in its own layer
        if (secure) o->kind = FIG_RADIO_THREAD;
        else if (i + 2 <= n && (f[i] & 0x3C) == 0x08) o->kind = FIG_RADIO_ZIGBEE;      // (its network layer's protocol version 2)
    }
    return true;
}

/// A network heard again, or a new one.
static void add(fig_radio_scan_t *s, uint16_t seen[FIG_RADIO_NETS][8], const fig_radio_net_t *o, uint16_t src)
{
    int i = 0;
    while (i < s->n && (s->net[i].channel != o->channel || s->net[i].pan != o->pan)) i++;
    if (i == FIG_RADIO_NETS) return;
    fig_radio_net_t *t = &s->net[i];
    if (i == s->n) { *t = *o; t->heard = 0; memset(seen[i], 0, sizeof seen[i]); s->n++; }
    if (o->rssi > t->rssi) t->rssi = o->rssi;
    if (o->kind && (!t->kind || o->has_ext)) t->kind = o->kind;
    if (o->has_ext) { t->has_ext = true; memcpy(t->ext, o->ext, 8); }
    if (o->name[0]) memcpy(t->name, o->name, sizeof t->name);
    t->joinable |= o->joinable;
    if (!src) return;
    for (int k = 0; k < 8; k++) {
        if (seen[i][k] == src) return;
        if (!seen[i][k]) { seen[i][k] = src; t->heard++; return; }
    }
}
static int by_rssi(const void *a, const void *b) { return ((const fig_radio_net_t *)b)->rssi - ((const fig_radio_net_t *)a)->rssi; }

// ----- the scan -----

typedef struct { fig_radio_scan_t s; uint16_t seen[FIG_RADIO_NETS][8]; } work_t;
static work_t *work;                         // while one runs
static volatile bool fresh, over;            // work->s has something new; the scan has ended

#if defined BOARD_HAS_RADIO && !defined HOST
#include "esp_coexist.h"
#include "esp_ieee802154.h"
#include "freertos/queue.h"

static SemaphoreHandle_t lock;               // work->s
typedef struct { uint8_t n; int8_t rssi; uint8_t f[126]; } heard_t;
static QueueHandle_t heard;
static TaskHandle_t task;
static volatile int8_t edLevel;

static void IRAM_ATTR on_rx(uint8_t *frame, esp_ieee802154_frame_info_t *info)
{
    if (heard && frame[0] >= 5 && frame[0] <= 127) {
        static heard_t h;                    // (one interrupt at a time)
        h.n = frame[0] - 2; h.rssi = info->rssi;             // (without its check sequence, where the driver puts the level)
        for (int i = 0; i < h.n; i++) h.f[i] = frame[1 + i];
        BaseType_t w = pdFALSE;
        xQueueSendFromISR(heard, &h, &w);
        if (w) portYIELD_FROM_ISR();
    }
    esp_ieee802154_receive_handle_done(frame);
}
static void IRAM_ATTR on_ed(int8_t power)
{
    edLevel = power;
    BaseType_t w = pdFALSE;
    vTaskNotifyGiveFromISR(task, &w);
    if (w) portYIELD_FROM_ISR();
}
static void IRAM_ATTR on_tx(const uint8_t *f, const uint8_t *ack, esp_ieee802154_frame_info_t *i) { (void)f; (void)i; if (ack) esp_ieee802154_receive_handle_done(ack); }
static void IRAM_ATTR on_txf(const uint8_t *f, esp_ieee802154_tx_error_t e) { (void)f; (void)e; }

#define LISTEN_MS 170
static void scan_task(void *arg)
{
    (void)arg;
    esp_err_t e = esp_ieee802154_event_callback_list_register((esp_ieee802154_event_cb_list_t){
        .rx_done_cb = on_rx, .ed_done_cb = on_ed, .tx_done_cb = on_tx, .tx_failed_cb = on_txf });
    if (e == ESP_OK) e = esp_ieee802154_enable();
    if (e == ESP_OK) {
        esp_coex_wifi_i154_enable();
        esp_ieee802154_set_promiscuous(true);
        esp_ieee802154_set_rx_when_idle(true);
        esp_ieee802154_receive();                                          // (it measures no level before it has listened once)
        vTaskDelay(pdMS_TO_TICKS(5));
        for (int i = 0; i < FIG_RADIO_CHANNELS; i++) {
            const int ch = FIG_RADIO_FIRST + i;
            esp_ieee802154_set_channel(ch);
            int level = FIG_RADIO_QUIET;
            for (int k = 0; k < 6; k++) {                                  // six looks of 4 ms: Wi-Fi comes in bursts
                ulTaskNotifyTake(pdTRUE, 0);
                if (esp_ieee802154_energy_detect(250) != ESP_OK) continue;
                if (ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(40)) && edLevel > level) level = edLevel;
            }
            esp_ieee802154_receive();
            // "is there a network here?": a beacon request to everyone, as IEEE 802.15.4 has it, twice
            static uint8_t ASK[] = { 10, 0x03, 0x08, 0, 0xFF, 0xFF, 0xFF, 0xFF, 0x07, 0, 0 };
            TickType_t t0 = xTaskGetTickCount();
            int asked = 0;
            for (;;) {
                const TickType_t gone = xTaskGetTickCount() - t0;
                if (gone >= pdMS_TO_TICKS(LISTEN_MS)) break;
                if (asked < 2 && gone >= pdMS_TO_TICKS(LISTEN_MS / 2) * asked) { ASK[3]++; esp_ieee802154_transmit(ASK, false); asked++; }
                heard_t h;
                if (xQueueReceive(heard, &h, pdMS_TO_TICKS(10)) != pdTRUE) continue;
                fig_radio_net_t o;
                uint16_t src;
                if (!radio_parse(h.f, h.n, ch, h.rssi, &o, &src)) continue;
                xSemaphoreTake(lock, portMAX_DELAY);
                add(&work->s, work->seen, &o, src);
                xSemaphoreGive(lock);
            }
            xSemaphoreTake(lock, portMAX_DELAY);
            work->s.level[i] = (int8_t)level;
            work->s.done = (uint8_t)(i + 1);
            xSemaphoreGive(lock);
            fresh = true;
        }
        esp_ieee802154_set_rx_when_idle(false);
        esp_ieee802154_sleep();
        esp_ieee802154_disable();
    }
    esp_ieee802154_event_callback_list_unregister();
    if (e != ESP_OK) { ESP_LOGW(TAG, "no scan: %s", esp_err_to_name(e)); work->s.error = FIG_ERR_IO; }
    over = fresh = true;
    vTaskDelete(NULL);
}
static bool start(void)
{
    if (!lock) lock = xSemaphoreCreateMutex();
    if (!heard) heard = xQueueCreate(8, sizeof(heard_t));
    if (lock && heard && xTaskCreate(scan_task, "radio", 3072, NULL, 4, &task) == pdPASS) return true;
    if (heard) { vQueueDelete(heard); heard = NULL; }
    return false;
}
#define LOCK() xSemaphoreTake(lock, portMAX_DELAY)
#define UNLOCK() xSemaphoreGive(lock)
static void step(void) { }
static void ended(void) { vQueueDelete(heard); heard = NULL; }
#elif defined HOST
// the simulator's air is the scenario's: `radio net CHANNEL zigbee|thread|other PAN RSSI [NAME|-] [join]`, `radio noise
// CHANNEL DBM`, `radio clear`; a scan takes 0.25 s a channel of its clock
static struct { fig_radio_net_t net[FIG_RADIO_NETS]; int n; int8_t level[FIG_RADIO_CHANNELS]; } *air;   // (none: silence)
static double t0;
static bool start(void) { t0 = fig_now(); return true; }
#define LOCK()
#define UNLOCK()
static void step(void)
{
    fig_radio_scan_t *s = &work->s;
    while (s->done < FIG_RADIO_CHANNELS && fig_now() - t0 >= 0.25 * (s->done + 1)) {
        const int ch = FIG_RADIO_FIRST + s->done;
        s->level[s->done] = air && air->level[s->done] ? air->level[s->done] : (int8_t)(-92 + s->done * 5 % 4);
        for (int i = 0; air && i < air->n; i++) if (air->net[i].channel == ch) { add(s, work->seen, &air->net[i], 1); s->net[s->n - 1].heard = air->net[i].heard; }
        s->done++;
        fresh = true;
    }
    if (s->done == FIG_RADIO_CHANNELS) over = true;
}
static void ended(void) { }
void host_radio(const char *args)
{
    char k[12] = "", name[24] = "", join[8] = "";
    int ch = 0, rssi = -60;
    unsigned pan = 0;
    if (!air && !(air = calloc(1, sizeof *air))) return;
    if (!strncmp(args, "clear", 5)) memset(air, 0, sizeof *air);
    else if (sscanf(args, "noise %d %d", &ch, &rssi) == 2 && ch >= FIG_RADIO_FIRST && ch < FIG_RADIO_FIRST + FIG_RADIO_CHANNELS) air->level[ch - FIG_RADIO_FIRST] = (int8_t)rssi;
    else if (sscanf(args, "net %d %11s %x %d %23s %7s", &ch, k, &pan, &rssi, name, join) >= 4 && air->n < FIG_RADIO_NETS) {
        fig_radio_net_t *o = &air->net[air->n++];
        *o = (fig_radio_net_t){ .kind = k[0] == 'z' ? FIG_RADIO_ZIGBEE : k[0] == 't' ? FIG_RADIO_THREAD : FIG_RADIO_OTHER, .channel = (uint8_t)ch,
                                .pan = (uint16_t)pan, .rssi = (int8_t)rssi, .joinable = join[0] == 'j', .heard = (uint8_t)(1 + (pan & 3)) };
        if (name[0] && name[0] != '-') snprintf(o->name, sizeof o->name, "%.16s", name);
    }
}
#else       // no such radio in this chip (board_caps says so, and nothing below starts)
static bool start(void) { return false; }
#define LOCK()
#define UNLOCK()
static void step(void) { }
static void ended(void) { }
#endif

volatile bool fig__radio_taken;
fig_err_t fig_radio_scan(void)
{
    if (!(board_caps() & BOARD_CAP_RADIO)) return FIG_ERR_UNSUPPORTED;
    if (work) return FIG_OK;
    if (fig__radio_taken) return FIG_ERR_BUSY;
    if (!shown && !(shown = heap_caps_calloc(1, sizeof *shown, MALLOC_CAP_SPIRAM))) return FIG_ERR_NO_MEM;
    if (!(work = heap_caps_calloc(1, sizeof *work, MALLOC_CAP_SPIRAM))) return FIG_ERR_NO_MEM;
    memset(work->s.level, FIG_RADIO_QUIET, sizeof work->s.level);
    work->s.running = true;
    fresh = over = false;
    if (!start()) { heap_caps_free(work); work = NULL; return FIG_ERR_NO_MEM; }
    *shown = work->s; shownVer++;
    return FIG_OK;
}

static void say(void)
{
    const fig_radio_scan_t *s = shown;
    for (int i = 0; i < FIG_RADIO_CHANNELS; i++) printf("@RADIO %d: %d dBm\n", FIG_RADIO_FIRST + i, s->level[i]);
    for (int i = 0; i < s->n; i++) {
        const fig_radio_net_t *o = &s->net[i];
        printf("@RADIO %s channel %d PAN %04x %d dBm, %d heard%s %s\n", fig_radio_kind_name(o->kind), o->channel, o->pan, o->rssi, o->heard, o->joinable ? ", open" : "", o->name);
    }
    printf("@OK radio %d networks, the best channel %d%s\n", s->n, fig_radio_best(), s->error ? " (it failed)" : "");
}

static volatile bool conAsk;
static bool conSay;
/// Each frame: the scan's news into what apps read.
void fig__radio_frame(void)
{
    if (conAsk) {
        conAsk = false; conSay = true;
        const fig_err_t e = fig_radio_scan();
        if (e) { conSay = false; printf("@ERR radio: %s\n", fig_err_str(e)); }
    }
    if (!work) return;
    step();
    if (!fresh) return;
    fresh = false;
    const bool last = over;
    LOCK();
    *shown = work->s;
    UNLOCK();
    if (last) { shown->running = false; shown->at = fig_now(); heap_caps_free(work); work = NULL; ended(); }
    qsort(shown->net, shown->n, sizeof shown->net[0], by_rssi);
    shownVer++;
    if (last) {
        ESP_LOGI(TAG, "scan: %d networks, the best channel %d", shown->n, fig_radio_best());
        if (conSay) { conSay = false; say(); }
    }
}
static void cmd_radio(const char *a, const char *b) { (void)a; (void)b; conAsk = true; }
void fig__radio_init(void) { if (board_caps() & BOARD_CAP_RADIO) fig_console_add("radio", cmd_radio); }
