// The drivers installed (drivers.h): kept on flash, read as the hub starts, found for a device; and the console's `driver`.
// drivers_read.c reads their language.
#include "drivers.h"

#include <stdio.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "hub.h"
#include "zigbee.h"

// ----- those installed -----

static drv_t **list;                     // by name, DRV_MAX of them (made with the first)
static int count;
static uint32_t ver;
int drv_count(void) { return count; }
const drv_t *drv_at(int i) { return i >= 0 && i < count ? list[i] : NULL; }
uint32_t drv_version(void) { return ver; }
static int find(const char *name) { for (int i = 0; i < count; i++) if (!strcmp(list[i]->name, name)) return i; return -1; }

static bool names(const drv_t *d, const char *maker) { for (int m = 0; m < d->makers; m++) if (!strcmp(d->maker[m], maker)) return true; return false; }
const drv_t *drv_for(const char *maker, const char *model)
{
    const drv_t *any = NULL;
    for (int i = 0; i < count && model[0]; i++) {
        const drv_t *d = list[i];
        if (strcmp(d->model, model)) continue;
        if (!d->makers) { if (!any) any = d; }
        else if (names(d, maker)) return d;
    }
    return any;
}
static bool same_devices(const drv_t *a, const drv_t *b)
{
    if (strcmp(a->model, b->model) || !a->makers != !b->makers) return false;
    if (!a->makers) return true;
    for (int m = 0; m < a->makers; m++) if (names(b, a->maker[m])) return true;
    return false;
}
static bool put_in(drv_t *d)             // in its place, or in place of the one with its name (freed once nobody uses it)
{
    if (!list && !(list = heap_caps_calloc(DRV_MAX, sizeof *list, MALLOC_CAP_SPIRAM))) return false;
    drv_t *old = NULL;
    int i = find(d->name);
    if (i >= 0) { old = list[i]; list[i] = d; }
    else {
        if (count == DRV_MAX) return false;
        for (i = count++; i > 0 && strcmp(list[i - 1]->name, d->name) > 0; i--) list[i] = list[i - 1];
        list[i] = d;
    }
    ver++;
    zb_drivers_changed();
    heap_caps_free(old);
    return true;
}
static void key_of(const char *name, char k[32]) { snprintf(k, 32, "drv/%.20s", name); }
fig_err_t drv_install(const char *name, const char *text, int len, drv_error_t *e)
{
    char k[32];
    drv_t *d = drv_read(text, len, e);
    if (!d) return FIG_ERR_ARG;
    snprintf(d->name, sizeof d->name, "%s", name);
    if (find(name) < 0 && count == DRV_MAX) e->why = TRN("No more drivers fit");
    for (int i = 0; i < count; i++) if (strcmp(list[i]->name, name) && same_devices(list[i], d)) e->why = TRN("Another driver is for it already");
    if (e->why) { heap_caps_free(d); return FIG_ERR_ARG; }
    key_of(name, k);
    const fig_err_t r = fig_store_put(&HUB_APP, k, text, len);
    if (r || !put_in(d)) { heap_caps_free(d); if (!r) fig_store_delete(&HUB_APP, k); return r ? r : FIG_ERR_NO_MEM; }
    ESP_LOGI("drivers", "%s installed", name);
    return FIG_OK;
}
fig_err_t drv_remove(const char *name)
{
    char k[32];
    key_of(name, k);
    const fig_err_t e = fig_store_delete(&HUB_APP, k);
    const int i = find(name);
    if (i < 0) return e ? e : FIG_ERR_NOT_FOUND;
    drv_t *old = list[i];
    memmove(&list[i], &list[i + 1], (size_t)(count - i - 1) * sizeof list[0]);
    count--; ver++;
    zb_drivers_changed();
    heap_caps_free(old);
    return FIG_OK;
}
static void load(const char *key, int len, void *ctx)
{
    drv_error_t e;
    char *t = ctx, name[DRV_NAME];
    int n = 0;
    if (len > DRV_TEXT_MAX || count == DRV_MAX || strlen(key) < 5 || strlen(key + 4) >= sizeof name || fig_store_get(&HUB_APP, key, t, DRV_TEXT_MAX, &n) != FIG_OK) return;
    memcpy(name, key + 4, strlen(key + 4) + 1);
    drv_t *d = drv_read(t, n, &e);
    if (!d) { ESP_LOGW("drivers", "%s isn't used: line %d, %s", name, e.line, e.why); return; }          // (written for another version)
    memcpy(d->name, name, sizeof name);
    if (!put_in(d)) heap_caps_free(d);
}

// ----- the console's, from a computer on USB (bin/hom32-board driver FILE) -----
//   driver                     those installed
//   driver begin NAME, driver + LINE …, driver end      one installed, or the line that's wrong
//   driver rm NAME
//   driver watch [off]         what every device says from now on, as attributes and data points: what a driver is written from
// The command comes on the console's task: it gathers the lines, and the frame does the rest.

static struct { char *text; int n; bool over; char name[DRV_NAME]; } In;
static volatile uint8_t want;            // 1 list, 2 install, 3 remove
static double watchTill;
static volatile uint8_t wantWatch;       // 1 off, 2 on
bool drv_watching(void) { return watchTill > 0 && fig_now() < watchTill; }

static void cmd_driver(const char *a, const char *b)
{
    char verb[8] = "";
    if (!b && a && (b = strchr(a, ' '))) b++;                // (the simulator hands the words as one)
    if (a) snprintf(verb, sizeof verb, "%.*s", (int)strcspn(a, " "), a);
    if (want) { printf("@ERR driver: busy\n"); return; }
    if (!verb[0] || !strcmp(verb, "list")) want = 1;
    else if (!strcmp(verb, "watch")) wantWatch = b && !strcmp(b, "off") ? 1 : 2;
    else if (!strcmp(verb, "begin") || !strcmp(verb, "rm")) {
        if (!b || !drv_name(b, In.name)) { printf("@ERR driver: a name\n"); return; }
        if (verb[0] == 'r') { want = 3; return; }
        if (!In.text) In.text = heap_caps_malloc(DRV_TEXT_MAX, MALLOC_CAP_SPIRAM);
        In.n = 0; In.over = false;
        if (!In.text) printf("@ERR driver: no memory\n");
    } else if (!strcmp(verb, "+") && In.text) {
        const int n = b ? (int)strlen(b) : 0;
        if (In.n + n + 1 > DRV_TEXT_MAX) { In.over = true; return; }
        if (n) memcpy(In.text + In.n, b, (size_t)n);
        In.n += n; In.text[In.n++] = '\n';
    } else if (!strcmp(verb, "end") && In.text) want = 2;
    else printf("@ERR driver: list, begin NAME, + LINE, end, rm NAME, watch [off]\n");
}
void drv_frame(void)
{
    if (wantWatch) { watchTill = wantWatch == 2 ? fig_now() + 600 : 0; wantWatch = 0; printf("@OK driver watch %s\n", watchTill > 0 ? "on, for ten minutes" : "off"); }
    if (!want) return;
    if (want == 1) {
        for (int i = 0; i < count; i++) printf("@DRIVER %s \"%s\" \"%s\"%s, %d devices\n", list[i]->name, list[i]->model, list[i]->makers ? list[i]->maker[0] : "", list[i]->makers > 1 ? " …" : "", zb_driven(list[i]));
        printf("@OK driver %d installed\n", count);
    } else if (want == 2) {
        drv_error_t e = { 0, TRN("Longer than 3 KB") };
        const fig_err_t r = In.over ? FIG_ERR_ARG : drv_install(In.name, In.text, In.n, &e);
        if (!r) printf("@OK driver %s installed, %d devices\n", In.name, zb_driven(list[find(In.name)]));
        else printf("@ERR driver %s: line %d: %s\n", In.name, e.line, e.why ? e.why : fig_err_str(r));
        heap_caps_free(In.text); In.text = NULL;
    } else {
        const fig_err_t r = drv_remove(In.name);
        printf(r ? "@ERR driver %s: %s\n" : "@OK driver %s removed\n", In.name, fig_err_str(r));
    }
    fflush(stdout);
    want = 0;
}
#ifdef HOST
void drv__forget(void) { while (count) heap_caps_free(list[--count]); }      // (the simulator's power cut: they come back from flash)
#endif
void drv_init(void)
{
    char *t = heap_caps_malloc(DRV_TEXT_MAX, MALLOC_CAP_SPIRAM);
    if (t) fig_store_keys(&HUB_APP, "drv/", load, t);
    heap_caps_free(t);
    fig_console_add("driver", cmd_driver);
}
