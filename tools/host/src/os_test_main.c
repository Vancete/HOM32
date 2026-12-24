// The firmware make test runs: the hub, as main/main.c registers it, and a fixture stopwatch (fixture_stopwatch.c) the
// scenarios try with what any app can do: a screen of its own, a tile, complications, an ongoing activity. The toolkit's
// fixture screens (pills, circular) are pushed by it too.
#include "fig_os.h"
#include "fig_hub.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"

// The fixtures' console words (pills, circular) run on the console's task: they hand the screen to the frame loop here,
// and the fixture stopwatch's on_frame pushes it (screens change only on the frame loop: nav.c)
static const fig_screen_t *volatile fixture_push;
// `console mistake WHAT`: mistakes the harness must catch (tools/host/mistakes/*.scn, make test): a screen changed from
// the console's task (push), a frame callback that never returns (spin) or blocks for 4 s (block), a task that runs
// past its stack (stack)
static volatile int fixture_mistake;

#include "fixture_stopwatch.c"
#include "fixture_pills.c"
#include "fixture_circular.c"

static int deep(int n) { volatile char b[1024]; b[0] = (char)n; if (!n) ESP_LOGI("mistake", "bottom at %p", (void *)b); return n ? deep(n - 1) + b[0] : 0; }
static void overflow_task(void *arg) { (void)arg; ESP_LOGI("mistake", "deep %d", deep(256)); vTaskDelete(NULL); }
extern const fig_screen_t FIG_SCREEN_SETTINGS;
static void mistake_cmd(const char *a, const char *b)
{
    (void)b;
    if (!a) return;
    if (!strcmp(a, "push")) fig_nav_push(&FIG_SCREEN_SETTINGS, FIG_ENTER_PUSH);   // wrong: from the console's task
    else if (!strcmp(a, "spin")) fixture_mistake = 1;
    else if (!strcmp(a, "block")) fixture_mistake = 2;
    else if (!strcmp(a, "stack")) xTaskCreate(overflow_task, "small", 2048, NULL, 2, NULL);
}

void app_main(void)
{
    fig_app_register(&HUB_APP);
    fig_app_register(&STOPWATCH_APP);
    fig_console_add("pills", pills_cmd);
    fig_console_add("circular", circular_cmd);
    fig_console_add("mistake", mistake_cmd);
    fig_run();
}
