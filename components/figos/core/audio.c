#include "fig_os.h"
#include "audio.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "board.h"
#include "console.h"
#include "esp_codec_dev.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_timer.h"
#include "pm.h"

static const char *TAG = "audio";
#define CHUNK 320                                      // 20 ms

static volatile float liveLevel = -1;                  // audio_level
static SemaphoreHandle_t outLock;                       // the speaker has one writer at a time (speech or a sound)
static volatile bool speechOn;                          // audio_play … audio_play_end
static QueueHandle_t sfxQ;
#define FIG_SFX_TONE 0xFF                                  // on sfxQ: the speaker check (audio_tone), not a sound kind
static void tone_play(void);

// ----- short sounds (the board has no motor: these are its feedback). Each note: a sine with an 8 ms exponential
// attack and an exponential decay over its length, 30 ms between notes (the prototype's sfx()). -----
typedef struct { float f, d; } note_t;
static const note_t FIG_SFX_NOTES[][3] = {
    [FIG_SFX_CLICK] = { { 1400, 0.025f }, { 0, 0 } },
    [FIG_SFX_START] = { { 660, 0.05f }, { 990, 0.07f } },
    [FIG_SFX_SUCCESS] = { { 740, 0.06f }, { 1110, 0.10f } },
    [FIG_SFX_FAILURE] = { { 300, 0.09f }, { 220, 0.12f } },
    [FIG_SFX_ARMED] = { { 1800, 0.02f }, { 0, 0 } },
    [FIG_SFX_NOTIFY] = { { 880, 0.07f }, { 880, 0.07f } },
    [FIG_SFX_ALARM] = { { 1046, 0.08f }, { 1319, 0.08f }, { 1568, 0.16f } },
};

// ----- the codecs' power (pm.h): the speaker's (ES8311, and the amplifier) is opened by the first sound and closed
// 1.5 s after the last; the microphones' (ES7210) is open while recording. Closed, a codec is suspended, the amplifier
// off and the I2S channel stopped (an I2S channel running holds the APB clock: no light sleep). With "pm" "off" both
// stay open, as before. -----
#define SPK_IDLE_US 1500000
static const esp_codec_dev_sample_info_t FS = { .sample_rate = AUDIO_RATE, .channel = 2, .bits_per_sample = 16 };
static bool spkOpen;
static int volume = 75;
static volatile int64_t lastOut;

#define FIG_SFX_WATCH (-1)                                  // on sfxQ: the speaker opened: the sound task starts its idle watch
static void spk_open(void)              // outLock held
{
    if (spkOpen) return;
    pm_busy(PM_SPEAKER, true);
    if (esp_codec_dev_open(board_speaker(), &FS) != ESP_CODEC_DEV_OK) ESP_LOGE(TAG, "speaker didn't open");
    esp_codec_dev_set_out_vol(board_speaker(), volume);
    spkOpen = true;
    lastOut = esp_timer_get_time();
    // (opened by speech or the recorder's chime on another task, the sound task may be blocked for good: wake it)
    if (sfxQ) { int w = FIG_SFX_WATCH; xQueueSend(sfxQ, &w, 0); }
}

static void spk_close(void)             // outLock held
{
    if (!spkOpen || !pm_enabled()) return;
    esp_codec_dev_close(board_speaker());
    spkOpen = false;
    pm_busy(PM_SPEAKER, false);
}

static void out_write(const int16_t *st, size_t frames)
{
    xSemaphoreTake(outLock, portMAX_DELAY);
    spk_open();
    esp_codec_dev_write(board_speaker(), (void *)st, frames * 4);
    lastOut = esp_timer_get_time();
    xSemaphoreGive(outLock);
}

static int16_t *sfxBuf;                                 // PSRAM (where there is some): the sound task's

/// Plays one sound on the calling task.
static void play_sfx(int kind, float gain)
{
    int16_t *st = sfxBuf;
    if (!st) return;
    const float peak = 0.12f * 32767 * gain;
    for (int n = 0; n < 3; n++) {
        note_t nt = FIG_SFX_NOTES[kind][n];
        if (nt.f <= 0) break;
        int total = (int)((nt.d + 0.03f) * AUDIO_RATE), len = (int)(nt.d * AUDIO_RATE);
        // an 8 ms exponential attack from 1/1200 of the peak, then an exponential decay to it over the rest
        const float w = 2 * 3.14159265f * nt.f / AUDIO_RATE, floor_ = 0.0001f / 0.12f;
        const int attack = (int)(0.008f * AUDIO_RATE);
        const int64_t c2 = (int64_t)(2 * cosf(w) * (1 << 29));                          // Q29
        const int64_t up = (int64_t)(expf(-logf(floor_) / attack) * (1 << 30));         // Q30, a sample's step
        const int64_t down = (int64_t)(expf(logf(floor_) / (len - attack)) * (1 << 30));
        int64_t y1 = 0, y2 = (int64_t)(-sinf(w) * (1 << 29));                           // Q29: sin(0), sin(-w)
        int64_t env = (int64_t)(peak * floor_ * 65536);                                 // Q16, the peak's units
        for (int i0 = 0; i0 < total; i0 += CHUNK) {
            int k = total - i0 < CHUNK ? total - i0 : CHUNK;
            for (int i = 0; i < k; i++) {
                int j = i0 + i;
                int32_t v = 0;
                if (j < len) {
                    // the sine as y[n] = 2 cos(w) y[n-1] - y[n-2] and the envelope as a product, both in fixed point: an
                    // expf and a sinf a sample took 40 % of a chip with no FPU while a sound played
                    int64_t y = ((c2 * y1) >> 29) - y2;
                    y2 = y1; y1 = y;
                    env = env * (j < attack ? up : down) >> 30;
                    v = (int32_t)((y * (env >> 8)) >> 37);
                }
                st[2 * i] = st[2 * i + 1] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
            }
            out_write(st, k);
        }
    }
}

static void sfx_task(void *arg)
{
    int kind;
    for (;;) {
        // while the speaker is open, a look every 0.5 s: closed once nothing has played for SPK_IDLE_US
        if (xQueueReceive(sfxQ, &kind, spkOpen ? pdMS_TO_TICKS(500) : portMAX_DELAY) != pdTRUE) {
            if (spkOpen && !speechOn && esp_timer_get_time() - lastOut > SPK_IDLE_US) {
                xSemaphoreTake(outLock, portMAX_DELAY);
                if (!speechOn && esp_timer_get_time() - lastOut > SPK_IDLE_US) spk_close();
                xSemaphoreGive(outLock);
            }
            continue;
        }
        if (kind == FIG_SFX_WATCH) continue;
        if (kind == FIG_SFX_TONE) tone_play();
        else if (!speechOn) play_sfx(kind & 0xFF, (kind >> 8) / 100.0f);
    }
}

void fig_sfx_gain(fig_sfx_t kind, float gain)
{
    { extern void fig__leds_sfx(int kind); fig__leds_sfx(kind); }   // (an alarm's ring is also the lights')
    if (!sfxQ || speechOn || kind < 0 || kind >= FIG_SFX_COUNT) return;
    if (gain < 0.25f) gain = 0.25f;
    if (gain > 2.5f) gain = 2.5f;
    int k = kind | (int)(gain * 100 + 0.5f) << 8;     // the kind and the gain in hundredths, one queue item
    xQueueSend(sfxQ, &k, 0);
}
void fig_sfx(fig_sfx_t kind) { fig_sfx_gain(kind, 1); }

static float level(const int16_t *s, size_t n)
{
    uint64_t sum = 0;
    for (size_t i = 0; i < n; i++) sum += (uint32_t)((int32_t)s[i] * s[i]);
    float rms = sqrtf((float)sum / (n ? n : 1)) / 32768.0f;
    // speech sits around −30 to −10 dBFS: that range is 0…1
    float db = 20 * log10f(rms + 1e-6f);
    float v = (db + 45) / 35;
    return v < 0 ? 0 : v > 1 ? 1 : v;
}

static int16_t *playBuf;                               // CHUNK × 2, PSRAM (internal RAM is Wi-Fi's)

static bool noAudio;                                   // no speaker (the CrowPanel): every call returns at once
void audio_init(void)
{
    if (!board_speaker()) {
        noAudio = true;
        ESP_LOGI(TAG, "no speaker on this board: sounds are silent (the LEDs and the screen are the feedback)");
        return;
    }
    outLock = xSemaphoreCreateMutex();
    sfxBuf = heap_caps_malloc(CHUNK * 2 * sizeof(int16_t), MALLOC_CAP_SPIRAM);
    playBuf = heap_caps_malloc(CHUNK * 2 * sizeof(int16_t), MALLOC_CAP_SPIRAM);
    sfxQ = xQueueCreate(4, sizeof(int));
    // opened once (a codec that doesn't answer shows at boot); with "pm" on it closes after the start chime
    xSemaphoreTake(outLock, portMAX_DELAY);
    spk_open();
    lastOut = esp_timer_get_time();
    xSemaphoreGive(outLock);
    // its stack in PSRAM (it writes the speaker, never with the cache off): internal RAM is the network's
    xTaskCreatePinnedToCoreWithCaps(sfx_task, "sfx", 3072, NULL, 6, NULL, 0, MALLOC_CAP_SPIRAM);
    ESP_LOGI(TAG, "audio ready, %d Hz", AUDIO_RATE);
}

void audio_volume(int pct)
{
    volume = pct;
    if (!outLock) return;
    xSemaphoreTake(outLock, portMAX_DELAY);
    if (spkOpen) esp_codec_dev_set_out_vol(board_speaker(), pct);
    xSemaphoreGive(outLock);
}

void audio_play(const int16_t *s, size_t n)
{
    if (noAudio) return;
    int16_t *st = playBuf;
    if (!st) return;
    while (n) {
        size_t k = n < CHUNK ? n : CHUNK;
        for (size_t i = 0; i < k; i++) st[2 * i] = st[2 * i + 1] = s[i];
        liveLevel = level(s, k);
        speechOn = true;
        out_write(st, k);
        s += k; n -= k;
    }
}

void audio_play_end(void) { liveLevel = -1; speechOn = false; }

float audio_level(void) { return liveLevel; }
bool audio_speaking(void) { return speechOn; }

// A short two-note chime, to check the speaker (console "tone", and once at start), played by the sound task (its stack
// is in PSRAM): it used to be a task of its own with a 4 KB internal stack, made at boot while internal RAM is at its
// lowest, and that was the boot's lowest point
static void tone_play(void)
{
    int16_t buf[CHUNK];
    const float f[2] = { 660, 880 };
    for (int k = 0; k < 2; k++) {
        const float w = 2 * 3.14159265f * f[k] / AUDIO_RATE;
        const int64_t c2 = (int64_t)(2 * cosf(w) * (1 << 29));
        int64_t y1 = 0, y2 = (int64_t)(-sinf(w) * (1 << 29));
        const int total = AUDIO_RATE / 4, in = AUDIO_RATE / 50, out = AUDIO_RATE / 20;   // up in 20 ms, down in 50
        for (int i0 = 0; i0 < total; i0 += CHUNK) {
            int n = total - i0 < CHUNK ? total - i0 : CHUNK;
            for (int i = 0; i < n; i++) {
                int j = i0 + i;
                int64_t y = ((c2 * y1) >> 29) - y2;
                y2 = y1; y1 = y;
                int amp = j < in ? 9000 * j / in : total - j < out ? 9000 * (total - j) / out : 9000;
                buf[i] = (int16_t)((y * amp) >> 29);
            }
            audio_play(buf, n);
        }
    }
    audio_play_end();   // (the chime counts as speech: no sound plays over it)
}

void audio_tone(void) { int k = FIG_SFX_TONE; if (sfxQ) xQueueSend(sfxQ, &k, 0); }
