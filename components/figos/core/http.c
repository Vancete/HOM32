// The HTTPS client service (http.h): requests in a PSRAM pool, one network task that runs them in turn with
// esp_http_client (TLS from the certificate bundle), and the answers handed back to the frame loop.
#include "fig_os.h"
#include "http.h"
#include "pm.h"

#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "cJSON.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "net.h"
#include "sse.h"

static const char *TAG = "http";

#define SLOTS 6                          // one running, four waiting, one being handed back
#if FIG_NO_PSRAM
#define BODY_MAX (12 * 1024)             // an answer, and as much again for its JSON tree, beside a TLS session
#else
#define BODY_MAX (64 * 1024)
#endif

typedef struct {
    int id;                              // 0: free
    bool cancelled;
    char *url;                           // (PSRAM)
    esp_http_client_method_t method;
    char *hdr;                           // the headers, "name\0value\0" nh times (PSRAM)
    int nh;
    bool big;                            // one of them, or the URL, is long: it has to fit the client's buffer whole
    char *send;                          // the body it sends (PSRAM)
    int send_len;
    char ctype[64];
    int timeout_ms;
    fig_http_cb cb;
    void *ctx;
    // the answer (the network task's until it's handed back)
    int status;
    fig_err_t error;
    bool too_big, oom;
    char *body;
    int len, cap;
    cJSON *json;
    float seconds;
} job_t;

static job_t *pool;                      // PSRAM
static QueueHandle_t todo, done;         // slot indices
static int nextId = 1;
static TaskHandle_t task;
static int64_t used;                     // when the last answer was handed back
static SemaphoreHandle_t tls;            // a handshake is 45 KB for a second or two: one at a time, this service's two sides

static void *ps_malloc(size_t n) { return heap_caps_malloc(n, MALLOC_CAP_SPIRAM); }

static esp_err_t on_event(esp_http_client_event_t *e)
{
    job_t *j = e->user_data;
    if (e->event_id != HTTP_EVENT_ON_DATA || !j) return ESP_OK;
    if (j->len + e->data_len + 1 > BODY_MAX) { j->too_big = true; return ESP_FAIL; }
    if (j->len + e->data_len + 1 > j->cap) {
        int cap = (j->len + e->data_len + 1) * 2;
        if (cap > BODY_MAX) cap = BODY_MAX;
        char *nb = ps_malloc(cap);
        if (!nb) { j->oom = true; return ESP_FAIL; }
        if (j->body) { memcpy(nb, j->body, j->len); heap_caps_free(j->body); }
        j->body = nb; j->cap = cap;
    }
    memcpy(j->body + j->len, e->data, e->data_len);
    j->len += e->data_len;
    j->body[j->len] = 0;
    return ESP_OK;
}

static void run(job_t *j)
{
    int64_t t0 = esp_timer_get_time();
    j->status = 0;
    if (!net_up()) { j->error = FIG_ERR_OFFLINE; ESP_LOGW(TAG, "#%d: no Wi-Fi", j->id); return; }
    esp_http_client_config_t cfg = { .url = j->url, .timeout_ms = j->timeout_ms, .crt_bundle_attach = esp_crt_bundle_attach,
                                     .event_handler = on_event, .user_data = j, .buffer_size = 2048, .buffer_size_tx = j->big ? 2048 : 1024,
                                     .method = j->method };
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (!c) { j->error = FIG_ERR_NO_MEM; return; }
    bool has_accept = false, has_ctype = false;
    const char *h = j->hdr;
    for (int i = 0; i < j->nh; i++) {
        const char *v = h + strlen(h) + 1;
        esp_http_client_set_header(c, h, v);
        has_accept |= !strcasecmp(h, "Accept");
        has_ctype |= !strcasecmp(h, "Content-Type");
        h = v + strlen(v) + 1;
    }
    if (!has_accept) esp_http_client_set_header(c, "Accept", "application/json");
    if (j->send_len) {
        if (!has_ctype) esp_http_client_set_header(c, "Content-Type", j->ctype);
        esp_http_client_set_post_field(c, j->send, j->send_len);
    }
    esp_err_t err = esp_http_client_perform(c);
    if (err == ESP_OK) j->status = esp_http_client_get_status_code(c);
    else {
        // (ESP-IDF reports a timeout as a failed connect or a failed read of the headers: the clock tells them apart)
        bool late = err == ESP_ERR_HTTP_EAGAIN || err == ESP_ERR_TIMEOUT || (esp_timer_get_time() - t0) / 1000 >= j->timeout_ms;
        j->error = j->too_big ? FIG_ERR_TOO_BIG : j->oom ? FIG_ERR_NO_MEM : late ? FIG_ERR_TIMEOUT : FIG_ERR_NETWORK;
        ESP_LOGW(TAG, "#%d: %s", j->id, esp_err_to_name(err));
    }
    esp_http_client_cleanup(c);
    j->seconds = (esp_timer_get_time() - t0) / 1e6f;
    if (j->status && j->body) j->json = cJSON_ParseWithLength(j->body, j->len);
    if (!j->status && j->body) { heap_caps_free(j->body); j->body = NULL; j->len = 0; }
    ESP_LOGI(TAG, "#%d: HTTP %d, %d bytes in %.2f s", j->id, j->status, j->len, j->seconds);
}

static bool one_at_a_time(void) { return tls || (tls = xSemaphoreCreateMutex()); }
static void worker(void *arg)
{
    (void)arg;
    for (;;) {
        int i;
        if (xQueueReceive(todo, &i, portMAX_DELAY) != pdTRUE) continue;
        if (!pool[i].cancelled) {
            xSemaphoreTake(tls, portMAX_DELAY);
            run(&pool[i]);
            xSemaphoreGive(tls);
        }
        xQueueSend(done, &i, portMAX_DELAY);
        pm_kick();                               // its callback runs on the frame loop, also with the screen off
    }
}

/// Everything or nothing: built privately and published last, so a failure leaves it as it was and the next request tries
/// again.
static bool init(void)
{
    if (pool) return true;
    if (!one_at_a_time()) return false;
    job_t *p = heap_caps_calloc(SLOTS, sizeof(job_t), MALLOC_CAP_SPIRAM);
    QueueHandle_t t = xQueueCreate(SLOTS, sizeof(int)), d = xQueueCreate(SLOTS, sizeof(int));
    if (p && t && d) {
        cJSON_Hooks hooks = { .malloc_fn = ps_malloc, .free_fn = heap_caps_free };   // parsed trees in PSRAM
        cJSON_InitHooks(&hooks);
        todo = t; done = d;
        pool = p;                                // (the worker reads these: they're set before it starts)
        // its stack in PSRAM (TLS needs a deep one; internal RAM is Wi-Fi's). Over the frame loop (3) where that has the other
        // core; beside it where there is one, the two in turns: over it a handshake (0.7 s of sums) stops what moves on the
        // screen, under it what moves leaves it no time
#if CONFIG_FREERTOS_UNICORE
        const int prio = 3;
#else
        const int prio = 4;
#endif
        if (xTaskCreatePinnedToCoreWithCaps(worker, "http", 8192, NULL, prio, &task, 0, MALLOC_CAP_SPIRAM) == pdPASS) return true;
        pool = NULL; todo = done = NULL;
    }
    ESP_LOGW(TAG, "couldn't start: no memory (the next request tries again)");
    if (t) vQueueDelete(t);
    if (d) vQueueDelete(d);
    heap_caps_free(p);
    return false;
}

static void job_free(job_t *j)
{
    if (j->json) cJSON_Delete(j->json);
    heap_caps_free(j->body);
    heap_caps_free(j->hdr);
    heap_caps_free(j->send);
    heap_caps_free(j->url);
    memset(j, 0, sizeof *j);
}

static bool method_of(const char *m, esp_http_client_method_t *out)
{
    static const struct { const char *n; esp_http_client_method_t v; } M[] = { { "GET", HTTP_METHOD_GET }, { "POST", HTTP_METHOD_POST },
        { "PUT", HTTP_METHOD_PUT }, { "PATCH", HTTP_METHOD_PATCH }, { "DELETE", HTTP_METHOD_DELETE } };
    for (size_t i = 0; i < sizeof M / sizeof M[0]; i++) if (!strcmp(m ? m : "GET", M[i].n)) { *out = M[i].v; return true; }
    return false;
}

int fig_http_request(const fig_http_request_t *r, fig_http_cb cb, void *ctx)
{
    esp_http_client_method_t method;
    if (!r || !r->url || !r->url[0] || !method_of(r->method, &method) || r->len < 0 || (r->len && !r->body) || r->nheaders < 0 ||
        (r->nheaders && !r->headers)) return FIG_ERR_ARG;
    const size_t ulen = strlen(r->url) + 1;
    if (ulen > FIG_HTTP_URL_MAX || r->len > FIG_HTTP_BODY_MAX || r->nheaders > FIG_HTTP_HEADERS_MAX) return FIG_ERR_TOO_BIG;
    size_t hbytes = 0;
    for (int i = 0; i < r->nheaders; i++) {
        const fig_http_header_t *h = &r->headers[i];
        if (!h->name || !h->name[0] || !h->value) return FIG_ERR_ARG;
        size_t n = strlen(h->name) + strlen(h->value) + 2;
        if (n > FIG_HTTP_HEADER_MAX) return FIG_ERR_TOO_BIG;
        hbytes += n;
    }
    if (!init()) return FIG_ERR_NO_MEM;
    int waiting = 0, free_ = -1;
    for (int i = 0; i < SLOTS; i++) { if (pool[i].id) waiting++; else if (free_ < 0) free_ = i; }
    if (free_ < 0 || waiting >= 5) return FIG_ERR_BUSY;
    char *hdr = hbytes ? ps_malloc(hbytes) : NULL, *send = r->len ? ps_malloc((size_t)r->len) : NULL, *url = ps_malloc(ulen);
    if ((hbytes && !hdr) || (r->len && !send) || !url) { heap_caps_free(hdr); heap_caps_free(send); heap_caps_free(url); return FIG_ERR_NO_MEM; }
    job_t *j = &pool[free_];
    memset(j, 0, sizeof *j);
    j->big = ulen > 512;
    size_t at = 0;
    for (int i = 0; i < r->nheaders; i++) {
        size_t a = strlen(r->headers[i].name) + 1, b = strlen(r->headers[i].value) + 1;
        j->big |= a + b > 512;
        memcpy(hdr + at, r->headers[i].name, a); memcpy(hdr + at + a, r->headers[i].value, b);
        at += a + b;
    }
    if (send) memcpy(send, r->body, (size_t)r->len);
    j->hdr = hdr; j->nh = r->nheaders; j->send = send; j->send_len = r->len; j->method = method;
    snprintf(j->ctype, sizeof j->ctype, "%s", r->content_type ? r->content_type : "application/json");
    j->url = memcpy(url, r->url, ulen);
    j->timeout_ms = r->timeout_ms > 0 ? r->timeout_ms : 10000;
    j->cb = cb; j->ctx = ctx;
    j->id = nextId++;
    if (nextId <= 0) nextId = 1;
    int i = free_;
    if (xQueueSend(todo, &i, 0) != pdTRUE) { job_free(j); return FIG_ERR_BUSY; }
    return pool[i].id;
}

int fig_http_get(const char *url, int timeout_ms, fig_http_cb cb, void *ctx)
{
    return fig_http_request(&(fig_http_request_t){ .url = url, .timeout_ms = timeout_ms }, cb, ctx);
}

void fig_http_cancel(int id)
{
    if (!pool || id <= 0) return;
    for (int i = 0; i < SLOTS; i++) if (pool[i].id == id) pool[i].cancelled = true;
}

bool fig_http_pending(int id)
{
    if (!pool || id <= 0) return false;
    for (int i = 0; i < SLOTS; i++) if (pool[i].id == id) return true;
    return false;
}

bool fig_http_online(void) { return net_up(); }

#if FIG_NO_PSRAM
#define IDLE_US 5000000
/// Nothing asked for a while: the task, its stack and the slots go back (12 KB, of about 150 there are; asking again makes
/// them anew). With every slot free the task does nothing but wait for the next one.
static void put_away(void)
{
    for (int i = 0; i < SLOTS; i++) if (pool[i].id) return;
    if (esp_timer_get_time() - used < IDLE_US || eTaskGetState(task) != eBlocked) return;
    vTaskDeleteWithCaps(task);
    vQueueDelete(todo); vQueueDelete(done);
    heap_caps_free(pool);
    pool = NULL; todo = done = NULL; task = NULL;
}
#endif

// ----- a server that speaks when it has something (fig_events_open): one connection, kept -----

#define READ_MS 5000                     // a read waits so long: that it was closed here is seen then
#define QUIET_MS 75000                   // … and with nothing at all in so long there is no one there
#define HOPS 3
typedef struct { fig_events_t e; char *text; } said_t;       // (text: the event's name and its data, in one piece)
static struct {
    char *url;
    fig_events_cb cb;                    // NULL: closed here
    void *ctx;
    volatile bool stop;
    bool over;                           // the last of it was handed over: the task is to go
    TaskHandle_t task;
    QueueHandle_t said;
} *E;

#ifndef HOST
static void tell(fig_events_t e, const char *event, const char *data)
{
    said_t s = { .e = e };
    if (data) {
        const size_t n = strlen(event) + 1, m = strlen(data) + 1;
        if (!(s.text = ps_malloc(n + m))) return;                // (as if it hadn't come)
        s.e.event = memcpy(s.text, event, n); s.e.data = memcpy(s.text + n, data, m);
    }
    xQueueSend(E->said, &s, portMAX_DELAY);
    pm_kick();                                                   // (the frame loop, also with the screen off)
}
static esp_err_t on_head(esp_http_client_event_t *e)
{
    char **const to = e->user_data;
    if (e->event_id != HTTP_EVENT_ON_HEADER || strcasecmp(e->header_key, "Location")) return ESP_OK;
    heap_caps_free(*to);
    const size_t n = strlen(e->header_value) + 1;
    *to = n <= FIG_HTTP_URL_MAX ? ps_malloc(n) : NULL;
    if (*to) memcpy(*to, e->header_value, n);
    return ESP_OK;
}
/// Another of the same service's hosts, over TLS: what follows the first dot is the same. (The URL has a token in it.)
static bool kin(const char *from, const char *to)
{
    if (strncmp(from, "https://", 8) || strncmp(to, "https://", 8)) return false;
    const char *a = strchr(from + 8, '.'), *b = strchr(to + 8, '.');
    if (!a || !b) return false;
    const size_t n = strcspn(a, "/:?#"), first = strcspn(to + 8, "/:?#@");
    return n > 1 && strcspn(b, "/:?#@") == n && to + 8 + first == b + n && !memcmp(a, b, n);
}
/// Its task: connects, reads until it ends or is closed, and says why it ended.
static void listener(void *arg)
{
    fig_events_t end = { .what = FIG_EVENTS_OVER, .error = FIG_ERR_NETWORK };
    char *to = NULL;
    esp_http_client_handle_t c = NULL;
    int status = 0;
    (void)arg;
    if (!net_up()) end.error = FIG_ERR_OFFLINE;
    else {
        const esp_http_client_config_t cfg = { .url = E->url, .timeout_ms = 15000, .crt_bundle_attach = esp_crt_bundle_attach, .event_handler = on_head, .user_data = &to,
                                               .buffer_size = 512, .buffer_size_tx = 2048 };
        xSemaphoreTake(tls, portMAX_DELAY);
        if (!E->stop && (c = esp_http_client_init(&cfg))) {
            esp_http_client_set_header(c, "Accept", "text/event-stream");
            for (int hop = 0; hop < HOPS; hop++) {
                status = 0;
                if (esp_http_client_open(c, 0) != ESP_OK || esp_http_client_fetch_headers(c) < 0) break;
                status = esp_http_client_get_status_code(c);
                if (status < 300 || status > 308 || !to || !kin(E->url, to)) break;
                esp_http_client_close(c);
                if (esp_http_client_set_url(c, to) != ESP_OK) break;
            }
        }
        xSemaphoreGive(tls);
        if (!c) end.error = FIG_ERR_NO_MEM;
    }
    ESP_LOGI(TAG, "events: HTTP %d, %u bytes of its stack never used", status, (unsigned)uxTaskGetStackHighWaterMark(NULL));
    if (status == 200) {
        sse_t s = { 0 };
        int quiet = 0;
        tell((fig_events_t){ .what = FIG_EVENTS_OPEN }, NULL, NULL);
        esp_http_client_set_timeout_ms(c, READ_MS);
        while (!E->stop) {
            char b;
            const int k = esp_http_client_read(c, &b, 1);        // (more at once would wait until they were all there)
            if (k == -ESP_ERR_HTTP_EAGAIN) {
                if ((quiet += READ_MS) < QUIET_MS) continue;
                end.error = FIG_ERR_TIMEOUT;
                break;
            }
            if (k <= 0) break;
            quiet = 0;
            if (sse_byte(&s, b)) tell((fig_events_t){ .what = FIG_EVENTS_SAID }, s.event, s.text);
        }
        sse_free(&s);
    } else if (status) { end.status = status; end.error = FIG_OK; }
    if (c) esp_http_client_cleanup(c);
    heap_caps_free(to);
    tell(end, NULL, NULL);
    vTaskSuspend(NULL);                                          // (the frame loop puts it away)
}
#endif

static void events_free(void)
{
    heap_caps_free(E->url);
    if (E->said) vQueueDelete(E->said);
    heap_caps_free(E);
    E = NULL;
}
fig_err_t fig_events_open(const char *url, fig_events_cb cb, void *ctx)
{
#ifdef HOST
    (void)url; (void)cb; (void)ctx;                              // (make NET=real: libcurl gives an answer once it is whole)
    return FIG_ERR_UNSUPPORTED;
#else
    const size_t n = url ? strlen(url) + 1 : 0;
    if (n < 2 || !cb) return FIG_ERR_ARG;
    if (n > FIG_HTTP_URL_MAX) return FIG_ERR_TOO_BIG;
    if (E) return FIG_ERR_BUSY;
    if (!one_at_a_time() || !(E = heap_caps_calloc(1, sizeof *E, MALLOC_CAP_SPIRAM))) return FIG_ERR_NO_MEM;
    E->cb = cb; E->ctx = ctx;
    if ((E->url = ps_malloc(n)) && (E->said = xQueueCreate(8, sizeof(said_t)))) {
        memcpy(E->url, url, n);
        // (beside the frame loop, as the worker is: init)
        if (xTaskCreatePinnedToCoreWithCaps(listener, "events", 8192, NULL, 3, &E->task, 0, MALLOC_CAP_SPIRAM) == pdPASS) return FIG_OK;
    }
    events_free();
    return FIG_ERR_NO_MEM;
#endif
}
void fig_events_close(void) { if (E) { E->cb = NULL; E->stop = true; } }
static void events_frame(void)
{
    said_t s;
    while (xQueueReceive(E->said, &s, 0) == pdTRUE) {
        const fig_events_cb cb = E->cb;
        if (s.e.what == FIG_EVENTS_OVER) { E->over = true; E->cb = NULL; }
        if (cb) cb(&s.e, E->ctx);
        heap_caps_free(s.text);
    }
    if (!E->over || eTaskGetState(E->task) != eSuspended) return;
    vTaskDeleteWithCaps(E->task);
    events_free();
}

void fig__http_frame(void)
{
    if (E) events_frame();
    if (!pool) return;
#if FIG_NO_PSRAM
    put_away();
    if (!pool) return;
#endif
    int i;
    while (xQueueReceive(done, &i, 0) == pdTRUE) {
        job_t *j = &pool[i];
        if (!j->cancelled && j->cb) {
            fig_http_result_t r = { .id = j->id, .status = j->status, .error = j->error, .body = j->body, .len = j->len, .json = j->json,
                                    .seconds = j->seconds };
            j->cb(&r, j->ctx);
        }
        job_free(j);
        used = esp_timer_get_time();
    }
}
