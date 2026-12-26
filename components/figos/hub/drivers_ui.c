// The drivers' page (Settings › Zigbee › Drivers): those installed, and the files in the memory card's folder "drivers", each
// read and checked before it can be installed. What isn't right says its line. Everything it holds is in one block of memory,
// made as it opens and freed once it has left.
#include "hub.h"
#include "zigbee.h"

#include <stdio.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "fig_files.h"

#define FOLDER "/drivers"
#define FILES 16
enum { T_HAVE = 1, T_FILE = 1 + DRV_MAX };
enum { F_WAIT, F_GOOD, F_SAME, F_BAD };

typedef struct {
    char file[40];
    uint8_t at;                          // F_*
    uint8_t line;                        // F_BAD: of its first mistake
    const char *why;
    char model[34];
} found_t;
typedef struct {
    hub_rows_t *R;
    int req, n, reading;                 // the request on its way; the files, and the one being read (-1: none)
    int install;                         // … and it's read to be installed
    bool listed, more, none;             // the card answered; it has more of them than fit; there is no card
    uint32_t ver, had;                   // what the rows show; the drivers the files were compared with
    char ask[DRV_NAME];                  // the one a dialog asks about
    found_t f[FILES];
} page_t;
static page_t *G;

static void build(bool keep);
static void read_next(void);
static void had(const fig_files_result_t *r, void *ctx)       // a file's text
{
    (void)ctx;
    if (!G) return;
    G->req = 0;
    if (G->reading < 0 || G->reading >= G->n) return;
    found_t *f = &G->f[G->reading];
    drv_error_t e = { 0, r->error ? TRN("The card can\xE2\x80\x99t read it") : NULL };
    char name[DRV_NAME];
    const bool named = drv_name(f->file, name);
    if (!named) e.why = TRN("Its name has no letters");
    if (!e.why && G->install) {
        const fig_err_t x = drv_install(name, (const char *)r->data, (int)r->len, &e);
        if (!x) fig_confirm_show(true, TR("Installed"), &HUB_APP);
        else { if (!e.why) e.why = TRN("It couldn\xE2\x80\x99t be kept"); fig_confirm_show(false, TR("Not installed"), &HUB_APP); }
    }
    if (!e.why) {
        drv_t *d = drv_read((const char *)r->data, (int)r->len, &e);
        if (d) {
            char have[4];
            int n = 0;
            char key[32];
            snprintf(key, sizeof key, "drv/%s", name);
            fig_store_get(&HUB_APP, key, have, 0, &n);
            f->at = F_GOOD;
            if (n == (int)r->len) {                            // (as long as the one kept: the same one?)
                char *t = heap_caps_malloc((size_t)n + 1, MALLOC_CAP_SPIRAM);
                if (t && fig_store_get(&HUB_APP, key, t, n, NULL) == FIG_OK && !memcmp(t, r->data, (size_t)n)) f->at = F_SAME;
                heap_caps_free(t);
            }
            memcpy(f->model, d->model, sizeof f->model);
            heap_caps_free(d);
        }
    }
    if (e.why) { f->at = F_BAD; f->why = e.why; f->line = (uint8_t)(e.line > 255 ? 255 : e.line); }
    G->install = 0;
    read_next();
    build(true);
}
static bool read_file(int i)
{
    char path[60];
    snprintf(path, sizeof path, FOLDER "/%s", G->f[i].file);
    G->reading = i;
    G->req = fig_files_read(path, 0, DRV_TEXT_MAX + 1, had, NULL);
    return G->req > 0;
}
static void read_next(void)
{
    G->reading = -1;
    for (int i = 0; i < G->n; i++) if (G->f[i].at == F_WAIT) { if (!read_file(i)) { G->f[i].at = F_BAD; G->f[i].why = TRN("The card can\xE2\x80\x99t read it"); continue; } return; }
}
static void listed(const fig_files_result_t *r, void *ctx)
{
    (void)ctx;
    if (!G) return;
    fig_card_t c;
    fig_card(&c);
    G->req = 0; G->listed = true; G->n = 0; G->more = r->more;
    G->none = c.state != FIG_CARD_READY;
    for (int i = 0; !r->error && i < r->n; i++) {
        const fig_file_t *x = &r->files[i];
        const size_t n = strlen(x->name);
        if (x->folder || x->name[0] == '.' || n < 5 || strcasecmp(x->name + n - 4, ".txt")) continue;
        if (G->n == FILES || n >= sizeof G->f[0].file) { G->more = true; continue; }
        found_t *f = &G->f[G->n++];
        memset(f, 0, sizeof *f);
        memcpy(f->file, x->name, n + 1);
    }
    read_next();
    build(true);
}
static void look(void)
{
    if (G->req > 0) fig_files_cancel(G->req);
    G->listed = false; G->n = 0; G->reading = -1; G->install = 0; G->had = drv_version();
    G->req = fig_files_list(FOLDER, listed, NULL);
    if (G->req <= 0) { G->req = 0; G->listed = G->none = true; }
}

static void build(bool keep)
{
    hub_rows_t *R = G->R;
    char b[120];
    G->ver = drv_version() + zb_version();
    hub_rows_begin(R, TR("Drivers"));
    if (!drv_count()) hub_row(R, HUB_NOTE, -1, -1, NULL, TR("A driver is a text file that says how a device strays from the standard. None is installed."));
    for (int i = 0; i < drv_count(); i++) {
        const drv_t *d = drv_at(i);
        const int n = zb_driven(d);
        snprintf(b, sizeof b, n == 1 ? TR("%s, 1 device") : TR("%s, %d devices"), d->model, n);
        hub_row(R, HUB_BUTTON, T_HAVE + i, FIG_ICON_DESCRIPTION, d->name, b);
        R->r[R->n - 1].b.kind = FIG_BTN_TONAL;
    }
    hub_row(R, HUB_SUB, -1, -1, TR("On the memory card"), NULL);
    if (!G->listed) hub_row(R, HUB_NOTE, -1, -1, NULL, TR("Reading the card"));
    else if (G->none) hub_row(R, HUB_NOTE, -1, -1, NULL, TR("There is no card in the hub."));
    else if (!G->n) hub_row(R, HUB_NOTE, -1, -1, NULL, TR("Put the files in a folder called \xE2\x80\x9C" "drivers\xE2\x80\x9D."));
    for (int i = 0; G->listed && i < G->n; i++) {
        const found_t *f = &G->f[i];
        if (f->at == F_WAIT) snprintf(b, sizeof b, "%s", TR("Reading it"));
        else if (f->at == F_SAME) snprintf(b, sizeof b, TR("%s, installed"), f->model);
        else if (f->at == F_GOOD) snprintf(b, sizeof b, TR("%s, tap to install"), f->model);
        else if (f->line) snprintf(b, sizeof b, TR("Line %d: %s"), f->line, TR(f->why));
        else snprintf(b, sizeof b, "%s", TR(f->why));
        const int k = hub_row(R, HUB_BUTTON, f->at == F_GOOD ? T_FILE + i : -1, FIG_ICON_SD_CARD, f->file, b);
        if (f->at == F_BAD) R->r[k].b.sub_role = 2;
    }
    if (G->more) hub_row(R, HUB_NOTE, -1, -1, NULL, TR("There are more than fit here."));
    fig_list_footer(&R->L, -1, TR("Look again"), true);
    hub_rows_end(R, keep);
}

static void enter(void)
{
    if (!G) {
        if (!(G = heap_caps_calloc(1, sizeof *G, MALLOC_CAP_SPIRAM))) return;
        if (!(G->R = hub_rows_new(DRV_MAX + FILES + 5))) { heap_caps_free(G); G = NULL; return; }
        look();
    }
    build(false);
}
static void step(float dt)
{
    if (!G) return;
    if (G->had != drv_version() && !G->req) {                  // (one more, or one less: which of the files are installed now?)
        G->had = drv_version();
        for (int i = 0; i < G->n; i++) G->f[i].at = F_WAIT;
        read_next();
        build(true);
    }
    if (G->ver != drv_version() + zb_version()) build(true);
    fig_list_step(&G->R->L, dt);
}
static void draw(const fig_xf_t *f, float a) { if (G) fig_list_draw(&G->R->L, f, a); }
static void press(float x, float y, bool d) { if (G) fig_list_press(&G->R->L, x, y, d); }
static bool drag(int p, int axis, float dx, float dy, float v) { (void)dx; (void)v; return G && fig_list_drag(&G->R->L, p, axis, dy); }
static void remove_yes(void *ctx)
{
    (void)ctx;
    if (!G) return;
    const bool ok = drv_remove(G->ask) == FIG_OK;
    fig_confirm_show(ok, ok ? TR("Removed") : TR("Not removed"), &HUB_APP);
}
static void tap(float x, float y)
{
    if (!G) return;
    const int k = hub_rows_hit(G->R, x, y);
    if (k != HUB_FOOTER && k < 1) return;
    fig_sfx(FIG_SFX_CLICK);
    if (k == HUB_FOOTER) { look(); build(true); return; }
    if (k >= T_FILE) { if (!G->req) { G->install = 1; if (!read_file(k - T_FILE)) G->install = 0; } return; }      // (read again: the card may have been changed)
    const drv_t *d = drv_at(k - T_HAVE);
    if (!d) return;
    char q[60];
    snprintf(G->ask, sizeof G->ask, "%s", d->name);
    snprintf(q, sizeof q, TR("Remove %s?"), d->name);
    fig_alert_open(&(fig_alert_t){ .app = &HUB_APP, .icon = FIG_ICON_CLOSE, .title = q, .text = TR("Its devices go back to what they say of themselves."), .on_confirm = remove_yes });
}
const fig_screen_t FIG_SCREEN_DRIVERS = { .name = "drivers", .app = &HUB_APP, .enter = enter, .step = step, .draw = draw, .press = press, .tap = tap, .drag = drag };

void hub_drivers_frame(void)
{
    if (!G) return;
    hub_rows_sweep(&G->R, &FIG_SCREEN_DRIVERS);
    if (G->R) return;
    if (G->req > 0) fig_files_cancel(G->req);
    heap_caps_free(G); G = NULL;
}
