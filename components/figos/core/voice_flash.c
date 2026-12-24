// See voice_flash.h.
#include "fig_os.h"
#include "voice_flash.h"

#include "esp_log.h"
#include "esp_partition.h"

static const char *TAG = "voice";

#define SECTOR 4096u

static const esp_partition_t *part;
static const uint8_t *map;
static uint32_t half;                      // bytes of each half
static int use = 1;                        // the half of the current recording, or the last
static uint32_t len;                       // its bytes so far
static volatile uint32_t clean[2];         // each half: erased from its start to here
static volatile bool recording;

size_t voice_flash_open(void)
{
    if (part) return half / 2;
    const esp_partition_t *p = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, "rec");
    if (!p) { ESP_LOGW(TAG, "no \"rec\" partition: recordings come back empty"); return 0; }
    esp_partition_mmap_handle_t h;
    const void *at = NULL;
    esp_err_t e = esp_partition_mmap(p, 0, p->size, ESP_PARTITION_MMAP_DATA, &at, &h);
    if (e != ESP_OK) { ESP_LOGE(TAG, "the \"rec\" partition can't be mapped: %s", esp_err_to_name(e)); return 0; }
    map = at;
    half = p->size / 2 / SECTOR * SECTOR;
    part = p;
    return half / 2;
}

static bool blank(uint32_t at)
{
    const uint32_t *w = (const uint32_t *)(map + at);
    for (int i = 0; i < (int)(SECTOR / 4); i++) if (w[i] != 0xFFFFFFFFu) return false;
    return true;
}

/// The next sector of half h made blank (one already blank costs a read). False on an error.
static bool clean_one(int h)
{
    uint32_t at = h * half + clean[h];
    if (!blank(at) && esp_partition_erase_range(part, at, SECTOR) != ESP_OK) return false;
    clean[h] += SECTOR;
    return true;
}

void voice_flash_begin(void)
{
    if (!part) return;
    recording = true;
    use ^= 1;
    len = 0;
}

bool voice_flash_add(const int16_t *s, size_t n)
{
    uint32_t b = n * 2;
    if (!part || len + b > half) return false;
    while (clean[use] < len + b) if (!clean_one(use)) return false;
    if (esp_partition_write(part, use * half + len, s, b) != ESP_OK) return false;
    len += b;
    return true;
}

const int16_t *voice_flash_end(size_t *n)
{
    *n = len / 2;
    if (!part) return NULL;
    recording = false;
    clean[use] = 0;                        // written to: cleaned again once the other half has the last recording
    return (const int16_t *)(map + use * half);
}

void voice_flash_idle(void)
{
    if (!part || recording) return;
    int h = use ^ 1;
    // blank sectors go by quickly (a read each): up to one erase, or 16 reads, a call
    for (int i = 0; i < 16 && clean[h] < half; i++) {
        bool was = blank(h * half + clean[h]);
        if (!clean_one(h) || !was) return;
    }
}
