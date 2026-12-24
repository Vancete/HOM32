// Read before every C file of figOS and its apps on a chip with no PSRAM and one core (the ESP32-C6: CMakeLists.txt's
// -include). The code asks for PSRAM by name wherever a buffer needn't be internal; here all memory is the same, so
// those requests take what there is. A task pinned to core 1 runs on the only core.
#pragma once
#define FIG_NO_PSRAM 1                    // what a size depends on: the buffers that are 16 to 960 KB in PSRAM
#ifndef __ASSEMBLER__
#include "esp_heap_caps.h"
#undef MALLOC_CAP_SPIRAM
#define MALLOC_CAP_SPIRAM MALLOC_CAP_8BIT

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/idf_additions.h"
static inline BaseType_t fig__one_core(BaseType_t c) { return c == 1 ? 0 : c; }
#define xTaskCreatePinnedToCore(fn, name, stack, arg, prio, out, core) \
    xTaskCreatePinnedToCore(fn, name, stack, arg, prio, out, fig__one_core(core))
#define xTaskCreatePinnedToCoreWithCaps(fn, name, stack, arg, prio, out, core, caps) \
    xTaskCreatePinnedToCoreWithCaps(fn, name, stack, arg, prio, out, fig__one_core(core), caps)
#endif
