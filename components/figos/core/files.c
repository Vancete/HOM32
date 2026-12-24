// The memory card (fig_files.h): requests in a small pool, a task that mounts the card, runs them in turn and hands them
// back to the frame loop, and that lets go of the card and ends after 20 s with nothing to do (its stack and the file
// system's buffers are about 10 KB, which nobody misses while no app uses the card). The simulator runs a request on the
// frame loop, on a folder of the computer (the scenario's `card FOLDER`).
#include "fig_os.h"
#include "fig_files.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "board.h"
#include "console.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "pm.h"

static const char *TAG = "files";

#ifdef BOARD_HAS_CARD
#define SLOTS 5                              // four waiting, one running or being handed back
#define IDLE_MS 20000

typedef enum { DO_LOOK, DO_LIST, DO_READ, DO_WRITE, DO_APPEND, DO_REMOVE } what_t;
typedef struct {
    int id;                                  // 0: free
    volatile bool done;
    bool cancelled, more;
    what_t what;
    char path[FIG_FILES_PATH_MAX];
    uint32_t at, len, size;                  // len: asked for, then what there is
    uint8_t *data;
    fig_file_t *files;
    int n;
    fig_err_t error;
    fig_files_cb cb;
    void *ctx;
} job_t;

static job_t *pool;                          // SLOTS of them
static int nextId = 1;
static fig_card_t card;                      // the frame loop's copy; `found` is the task's, handed over with a job
static uint32_t cardVer;
static fig_card_t found;
static bool mounted;

#ifdef HOST
#define ROOT host_card()
extern const char *host_card(void);          // board_host.c: the folder that is the card, NULL: none in the slot
#else
#define ROOT "/sd"
static SemaphoreHandle_t lock;               // the pool, and whether the task runs
static bool running;
#endif

void fig_card(fig_card_t *out) { *out = card; }
uint32_t fig_card_version(void) { return cardVer; }

// ----- the work (the task's; on the host the frame loop's) -----

static bool mount(void)
{
#ifdef HOST
    mounted = host_card() != NULL;
    found = (fig_card_t){ .state = mounted ? FIG_CARD_READY : FIG_CARD_NONE, .name = "SIMSD", .bytes = 32010928128ULL };
    return mounted;
#else
    if (mounted) return true;
    memset(&found, 0, sizeof found);
    const int r = board_card_mount(ROOT, found.name, &found.bytes);
    found.state = r == 0 ? FIG_CARD_READY : r > 0 ? FIG_CARD_UNREADABLE : FIG_CARD_NONE;
    mounted = r == 0;
    if (mounted) ESP_LOGI(TAG, "card %s, %u MB", found.name, (unsigned)(found.bytes >> 20));
    return mounted;
#endif
}
static void unmount(void)
{
#ifndef HOST
    if (mounted) { board_card_unmount(ROOT); ESP_LOGI(TAG, "card let go"); }
#endif
    mounted = false;
}

static fig_err_t err_of(int e)
{
    switch (e) {
    case ENOENT: case ENOTDIR: return FIG_ERR_NOT_FOUND;
    case ENOSPC: return FIG_ERR_FULL;
    case ENOMEM: return FIG_ERR_NO_MEM;
    default: return FIG_ERR_IO;
    }
}

static int by_name(const void *pa, const void *pb)
{
    const fig_file_t *a = pa, *b = pb;
    if (a->folder != b->folder) return a->folder ? -1 : 1;
    for (const char *x = a->name, *y = b->name;; x++, y++) {
        const int d = tolower((unsigned char)*x) - tolower((unsigned char)*y);
        if (d || !*x) return d;
    }
}

static fig_err_t list(job_t *j, const char *full)
{
    DIR *d = opendir(full);
    if (!d) return err_of(errno);
    int cap = 0;
    fig_err_t e = FIG_OK;
    for (struct dirent *de; (de = readdir(d));) {
        if (de->d_name[0] == '.' || !strcmp(de->d_name, "System Volume Information")) continue;     // (and what a Mac leaves)
        if (strlen(de->d_name) >= sizeof j->files[0].name) { j->more = true; continue; }   // (a name cut couldn't be opened)
        if (j->n == FIG_FILES_LIST_MAX) { j->more = true; break; }
        if (j->n == cap) {
            cap = cap ? cap * 2 : 8;
            fig_file_t *f = heap_caps_realloc(j->files, cap * sizeof *f, MALLOC_CAP_SPIRAM);
            if (!f) { e = FIG_ERR_NO_MEM; break; }
            j->files = f;
        }
        fig_file_t *f = &j->files[j->n];
        memset(f, 0, sizeof *f);
        snprintf(f->name, sizeof f->name, "%s", de->d_name);
        char p[FIG_FILES_PATH_MAX + 80 + 128];
        struct stat st;
        snprintf(p, sizeof p, "%s/%s", full, de->d_name);
        if (stat(p, &st)) continue;
        f->folder = S_ISDIR(st.st_mode); f->size = f->folder ? 0 : (uint32_t)st.st_size;
        j->n++;
    }
    closedir(d);
    if (j->n) qsort(j->files, j->n, sizeof *j->files, by_name);
    return e;
}

static fig_err_t read_part(job_t *j, const char *full)
{
    FILE *f = fopen(full, "rb");
    if (!f) return err_of(errno);
    fig_err_t e = FIG_OK;
    fseek(f, 0, SEEK_END);
    j->size = (uint32_t)ftell(f);
    uint32_t n = j->at >= j->size ? 0 : j->size - j->at < j->len ? j->size - j->at : j->len;
    j->data = heap_caps_malloc(n + 1, MALLOC_CAP_SPIRAM);
    if (!j->data) e = FIG_ERR_NO_MEM;
    else {
        fseek(f, j->at, SEEK_SET);
        j->len = (uint32_t)fread(j->data, 1, n, f);
        j->data[j->len] = 0;
        if (j->len < n) e = FIG_ERR_IO;
    }
    fclose(f);
    return e;
}

static fig_err_t write_all(job_t *j, char *full, size_t root)
{
    for (char *s = full + root + 1; (s = strchr(s, '/')); s++) {        // its folders
        *s = 0;
#if defined HOST && defined _WIN32
        mkdir(full);
#else
        mkdir(full, 0775);
#endif
        *s = '/';
    }
    FILE *f = fopen(full, j->what == DO_APPEND ? "ab" : "wb");
    if (!f) return err_of(errno);
    bool ok = !j->len || fwrite(j->data, 1, j->len, f) == j->len;
    int why = ok ? 0 : errno;
    j->size = (uint32_t)ftell(f);
    if (fclose(f) && ok) { ok = false; why = errno; }
    return ok ? FIG_OK : err_of(why);
}

static void run(job_t *j)
{
    if (!mount()) { j->error = FIG_ERR_OFFLINE; return; }
    char full[FIG_FILES_PATH_MAX + 128];
    const size_t root = strlen(ROOT);
    snprintf(full, sizeof full, j->path[0] ? "%s/%s" : "%s", ROOT, j->path);
    struct stat st;
    switch (j->what) {
    case DO_LOOK:
#ifdef HOST
        found.total = 32002539520ULL; found.free = 21474836480ULL;
#else
        if (!board_card_space(ROOT, &found.total, &found.free)) j->error = FIG_ERR_IO;
#endif
        break;
    case DO_LIST: j->error = list(j, full); break;
    case DO_READ: j->error = read_part(j, full); break;
    case DO_WRITE: case DO_APPEND: j->error = write_all(j, full, root); break;
    case DO_REMOVE:
        if (stat(full, &st)) j->error = err_of(errno);
        else if (S_ISDIR(st.st_mode) ? rmdir(full) : unlink(full)) j->error = err_of(errno);
        break;
    }
    // a card pulled out while it was mounted answers every request with an error: look for one again, once
    if (j->error == FIG_ERR_IO) { ESP_LOGW(TAG, "%s: %s", j->path, fig_err_str(j->error)); unmount(); }
}

#ifndef HOST
static void worker(void *arg)
{
    TickType_t last = xTaskGetTickCount();
    for (;;) {
        job_t *j = NULL;
        xSemaphoreTake(lock, portMAX_DELAY);
        for (int i = 0; i < SLOTS; i++)
            if (pool[i].id && !pool[i].done && (!j || pool[i].id < j->id)) j = &pool[i];
        const bool over = !j && xTaskGetTickCount() - last >= pdMS_TO_TICKS(IDLE_MS);
        if (over) running = false;
        xSemaphoreGive(lock);
        if (over) break;
        if (!j) { ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(1000)); continue; }
        if (!j->cancelled) run(j);
        j->done = true;
        pm_kick();                                   // its callback runs on the frame loop, also with the screen off
        last = xTaskGetTickCount();
    }
    unmount();
    vTaskDelete(NULL);
}
static TaskHandle_t task;
#endif

// ----- the frame loop's side -----

static int ask(what_t what, const char *path, uint32_t at, uint32_t len, const void *data, fig_files_cb cb, void *ctx)
{
    if (!(board_caps() & BOARD_CAP_CARD)) return FIG_ERR_UNSUPPORTED;
    if (!path) path = "";
    while (*path == '/') path++;
    const size_t pn = strlen(path);
    if (pn >= FIG_FILES_PATH_MAX || strstr(path, "..") || (!pn && what > DO_LIST) || (len && what >= DO_WRITE && !data)) return FIG_ERR_ARG;
    if (len > FIG_FILES_READ_MAX) return FIG_ERR_TOO_BIG;
#ifndef HOST
    if (!lock && !(lock = xSemaphoreCreateMutex())) return FIG_ERR_NO_MEM;
#endif
    if (!pool && !(pool = heap_caps_calloc(SLOTS, sizeof *pool, MALLOC_CAP_SPIRAM))) return FIG_ERR_NO_MEM;
    job_t *j = NULL;
    for (int i = 0; i < SLOTS && !j; i++) if (!pool[i].id) j = &pool[i];
    if (!j) return FIG_ERR_BUSY;
    uint8_t *copy = NULL;
    if (what == DO_WRITE || what == DO_APPEND) {
        if (len && !(copy = heap_caps_malloc(len, MALLOC_CAP_SPIRAM))) return FIG_ERR_NO_MEM;
        if (len) memcpy(copy, data, len);
    }
#ifndef HOST
    xSemaphoreTake(lock, portMAX_DELAY);
#endif
    *j = (job_t){ .what = what, .at = at, .len = len, .data = copy, .cb = cb, .ctx = ctx };
    memcpy(j->path, path, pn);
    while (j->path[0] && j->path[strlen(j->path) - 1] == '/') j->path[strlen(j->path) - 1] = 0;
    const int id = nextId++;
    if (nextId <= 0) nextId = 1;
    j->id = id;
#ifndef HOST
    bool ok = running;
    if (!running) ok = running = xTaskCreate(worker, "files", 5120, NULL, 3, &task) == pdPASS;
    if (!ok) { heap_caps_free(copy); memset(j, 0, sizeof *j); }
    else xTaskNotifyGive(task);
    xSemaphoreGive(lock);
    if (!ok) return FIG_ERR_NO_MEM;
#endif
    return id;
}

int fig_card_look(fig_files_cb cb, void *ctx) { return ask(DO_LOOK, "", 0, 0, NULL, cb, ctx); }
int fig_files_list(const char *p, fig_files_cb cb, void *ctx) { return ask(DO_LIST, p, 0, 0, NULL, cb, ctx); }
int fig_files_read(const char *p, uint32_t at, uint32_t max, fig_files_cb cb, void *ctx) { return ask(DO_READ, p, at, max, NULL, cb, ctx); }
int fig_files_write(const char *p, const void *d, uint32_t n, fig_files_cb cb, void *ctx) { return ask(DO_WRITE, p, 0, n, d, cb, ctx); }
int fig_files_append(const char *p, const void *d, uint32_t n, fig_files_cb cb, void *ctx) { return ask(DO_APPEND, p, 0, n, d, cb, ctx); }
int fig_files_remove(const char *p, fig_files_cb cb, void *ctx) { return ask(DO_REMOVE, p, 0, 0, NULL, cb, ctx); }
void fig_files_cancel(int id) { for (int i = 0; pool && id > 0 && i < SLOTS; i++) if (pool[i].id == id) pool[i].cancelled = true; }

/// Each frame: what is done, handed back in the order it was asked.
void fig__files_frame(void)
{
    if (!pool) return;
    for (;;) {
        job_t *j = NULL;
        for (int i = 0; i < SLOTS; i++) if (pool[i].id && (!j || pool[i].id < j->id)) j = &pool[i];
        if (!j) return;
#ifdef HOST
        if (!j->cancelled) run(j);
        j->done = true;
#endif
        if (!j->done) return;
        if (!j->cancelled) {
            if (memcmp(&found, &card, sizeof card)) {
                // (what an earlier look counted holds until the next one, for the same card)
                if (!found.total && found.state == FIG_CARD_READY && !strcmp(found.name, card.name)) { found.total = card.total; found.free = card.free; }
                card = found; cardVer++;
            }
            const fig_files_result_t r = { .id = j->id, .error = j->error, .data = j->what == DO_READ ? j->data : NULL,
                                           .len = j->what == DO_READ && !j->error ? j->len : 0, .size = j->size, .files = j->files,
                                           .n = j->n, .more = j->more };
            if (j->cb) j->cb(&r, j->ctx);
        }
        heap_caps_free(j->data); heap_caps_free(j->files);
        memset(j, 0, sizeof *j);                     // (its id goes last for the task: it only looks at one with an id)
    }
}

// ----- the console: `card` (look at it), `card ls [FOLDER]`, `card cat FILE`, `card write FILE WORDS`, `card rm FILE` -----

static struct { char w[8], rest[96]; volatile bool asked; } con;
static void con_done(const fig_files_result_t *r, void *ctx)
{
    static const char *const ST[] = { "not looked at", "none", "ready", "unreadable (not FAT)" };
    if (r->error) printf("@ERR card %s: %s (%s)\n", con.w, fig_err_str(r->error), ST[card.state]);
    else if (r->files || !strcmp(con.w, "ls")) {
        for (int i = 0; i < r->n; i++) printf("@CARD %10u %s%s\n", (unsigned)r->files[i].size, r->files[i].name, r->files[i].folder ? "/" : "");
        printf("@OK card ls %d%s\n", r->n, r->more ? " and more" : "");
    } else if (r->data) printf("%s\n@OK card cat %u of %u bytes\n", (const char *)r->data, (unsigned)r->len, (unsigned)r->size);
    else if (con.w[0]) printf("@OK card %s %u bytes\n", con.w, (unsigned)r->size);
    else printf("@OK card %s, %s, %u MB, %u MB free\n", ST[card.state], card.name, (unsigned)(card.total >> 20), (unsigned)(card.free >> 20));
}
static void cmd_card(const char *a, const char *b)
{
    if (con.asked) { printf("@ERR card: busy\n"); return; }
    char line[112];
    snprintf(line, sizeof line, "%s %s", a ? a : "", b ? b : "");
    con.w[0] = con.rest[0] = 0;
    sscanf(line, "%7s %95[^\n]", con.w, con.rest);
    for (int n = (int)strlen(con.rest); n && con.rest[n - 1] == ' ';) con.rest[--n] = 0;
    con.asked = true;                                // (the console's own task: the frame loop asks)
    pm_kick();
}
void fig__files_console(void)
{
    if (!con.asked) return;
    con.asked = false;
    int e;
    char *words = strchr(con.rest, ' ');
    if (!con.w[0]) e = fig_card_look(con_done, NULL);
    else if (!strcmp(con.w, "ls")) e = fig_files_list(con.rest, con_done, NULL);
    else if (!strcmp(con.w, "cat")) e = fig_files_read(con.rest, 0, 2048, con_done, NULL);
    else if (!strcmp(con.w, "rm")) e = fig_files_remove(con.rest, con_done, NULL);
    else if (!strcmp(con.w, "write") && words) { *words++ = 0; e = fig_files_write(con.rest, words, (uint32_t)strlen(words), con_done, NULL); }
    else { printf("@ERR card [ls [FOLDER] | cat FILE | write FILE WORDS | rm FILE]\n"); return; }
    if (e < 0) printf("@ERR card %s: %s\n", con.w, fig_err_str(e));
}
void fig__files_init(void) { if (board_caps() & BOARD_CAP_CARD) fig_console_add("card", cmd_card); }
#else       // no slot on this board, and nothing of it in its firmware
void fig_card(fig_card_t *out) { *out = (fig_card_t){ .state = FIG_CARD_NONE }; }
uint32_t fig_card_version(void) { return 0; }
int fig_card_look(fig_files_cb cb, void *ctx) { return FIG_ERR_UNSUPPORTED; }
int fig_files_list(const char *p, fig_files_cb cb, void *ctx) { return FIG_ERR_UNSUPPORTED; }
int fig_files_read(const char *p, uint32_t at, uint32_t max, fig_files_cb cb, void *ctx) { return FIG_ERR_UNSUPPORTED; }
int fig_files_write(const char *p, const void *d, uint32_t n, fig_files_cb cb, void *ctx) { return FIG_ERR_UNSUPPORTED; }
int fig_files_append(const char *p, const void *d, uint32_t n, fig_files_cb cb, void *ctx) { return FIG_ERR_UNSUPPORTED; }
int fig_files_remove(const char *p, fig_files_cb cb, void *ctx) { return FIG_ERR_UNSUPPORTED; }
void fig_files_cancel(int id) { }
void fig__files_frame(void) { }
void fig__files_console(void) { }
void fig__files_init(void) { }
#endif
