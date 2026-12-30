// The HTTPS client service (core/http.h) in scenario runs: the answers are the scenario's. Words:
//   http reply MATCH STATUS FILE   a request whose URL contains MATCH gets STATUS and FILE's contents (relative to the
//                                  scenario's folder; - : an empty body); the latest rule for a MATCH wins
//   http fail MATCH                a request whose URL contains MATCH gets status 0 (no connection)
//   http offline on|off            every request gets status 0 (Wi-Fi down), and fig_http_online() says so
//   http hold / http release       answers wait / come (each 0.3 s of the fake clock after its request, by default)
//   http clear                     no rules (an unmatched request: status 0, logged)
//   http say EVENT DATA            the server whose events are heard (fig_events_open) says one; in DATA $KEY is what was last sent to
//                                  a URL with key.json, $NOW the time in ms, $NOW-40 forty seconds ago. Opened, a rule for its URL answers
//   http cut                       … and ends it
// `expect sent WORDS`: one of the last requests had those words in its body. With FIGOS_HTTP_SENT=FILE every request goes there, a
// line each: its method and URL, a tab, its body.
// The report after a run lists the requests. With make NET=real, core/http.c (esp_http_client over libcurl) is
// compiled instead of this file.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "cJSON.h"
#include "esp_log.h"
#include "host_ext.h"
#include "http.h"
#include "sse.h"

double host_now(void);
time_t host_time(time_t *out);
static const char *TAG = "http";

#define RULES 16
static struct { char match[96]; int status; char *body; int len; bool used; } rules[RULES];
static int nrules;
static bool hold, offline;

#define JOBS 6
static struct { int id; bool cancelled; char url[FIG_HTTP_URL_MAX]; fig_http_cb cb; void *ctx; double at; } jobs[JOBS];
static int nextId = 1, requests;
static char log_[1024];
#define SENT 12
static char *sent[SENT];                 // the last bodies, the newest at (nsent - 1) % SENT
static int nsent;

bool host_http_sent(const char *words)
{
    for (int i = 0; i < SENT; i++) if (sent[i] && strstr(sent[i], words)) return true;
    return false;
}
static void keep(const fig_http_request_t *q)
{
    char *const b = calloc(1, (size_t)q->len + 1);
    if (q->len) memcpy(b, q->body, (size_t)q->len);
    free(sent[nsent % SENT]);
    sent[nsent++ % SENT] = b;
    const char *const to = getenv("FIGOS_HTTP_SENT");
    FILE *const f = to ? fopen(to, "ab") : NULL;
    if (!f) return;
    fprintf(f, "%s %s\t%s\n", q->method ? q->method : "GET", q->url, b);
    fclose(f);
}

static char *read_file(const char *name, int *len)
{
    char path[1024];
    const char *scn = host_scenario_path();
    const char *slash = scn ? strrchr(scn, '/') : NULL;
#ifdef _WIN32
    const char *bs = scn ? strrchr(scn, '\\') : NULL;    // (Windows paths: the scenario's folder either way)
    if (bs && (!slash || bs > slash)) slash = bs;
#endif
    if (name[0] != '/' && slash) snprintf(path, sizeof path, "%.*s/%s", (int)(slash - scn), scn, name);
    else snprintf(path, sizeof path, "%s", name);
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *b = malloc(n + 1);
    if (fread(b, 1, n, f) != (size_t)n) { free(b); fclose(f); return NULL; }
    fclose(f);
    b[n] = 0;
    *len = (int)n;
    return b;
}

// ----- a server that speaks (fig_events_open) -----

static struct { char url[FIG_HTTP_URL_MAX]; fig_events_cb cb; void *ctx; double at; bool open, over; int status; fig_err_t error; } ev;
static char lastKey[64], oldKey[64];      // the hub's key, and the one before
#define SAY 16
static char *says[SAY];                  // what it is to say, handed over on the frame loop
static int nsays, opened;

fig_err_t fig_events_open(const char *url, fig_events_cb cb, void *ctx)
{
    if (!url || !url[0] || !cb) return FIG_ERR_ARG;
    if (strlen(url) >= sizeof ev.url) return FIG_ERR_TOO_BIG;
    if (ev.cb) return FIG_ERR_BUSY;
    memset(&ev, 0, sizeof ev);
    snprintf(ev.url, sizeof ev.url, "%s", url);
    ev.cb = cb; ev.ctx = ctx; ev.at = host_now() + 0.3;
    opened++;
    return FIG_OK;
}
void fig_events_close(void) { ev.cb = NULL; ev.open = false; }
/// The words of a scenario as the server's bytes: "event: EVENT", "data: DATA", an empty line.
static bool say(const char *words)
{
    char *const b = malloc(strlen(words) * 4 + 256), *o = b;
    if (nsays == SAY || !strchr(words, ' ')) { free(b); return false; }
    o += sprintf(o, "event: %.*s\ndata: ", (int)strcspn(words, " "), words);
    for (const char *w = strchr(words, ' ') + 1; *w;) {
        if (!strncmp(w, "$KEY", 4)) { o += sprintf(o, "%s", lastKey); w += 4; }
        else if (!strncmp(w, "$OLD", 4)) { o += sprintf(o, "%s", oldKey); w += 4; }
        else if (!strncmp(w, "$NOW", 4)) {
            char *end = (char *)w + 4;
            const long less = *end == '-' ? strtol(end + 1, &end, 10) : 0;
            o += sprintf(o, "%lld", ((long long)host_time(NULL) - less) * 1000);
            w = end;
        } else *o++ = *w++;
    }
    strcpy(o, "\n\n");
    says[nsays++] = b;
    return true;
}
static void over(int status, fig_err_t error)
{
    const fig_events_cb cb = ev.cb;
    ev.cb = NULL; ev.open = false;
    cb(&(fig_events_t){ .what = FIG_EVENTS_OVER, .status = status, .error = error }, ev.ctx);
}
static void events_frame(void)
{
    static sse_t s;
    if (ev.cb && !ev.open && host_now() >= ev.at) {
        int k = -1;
        for (int j = 0; j < nrules; j++) if (strstr(ev.url, rules[j].match)) k = j;
        if (offline || k < 0 || !rules[k].status) over(0, offline ? FIG_ERR_OFFLINE : FIG_ERR_NETWORK);
        else if (rules[k].status != 200) over(rules[k].status, FIG_OK);
        else { ev.open = true; ev.cb(&(fig_events_t){ .what = FIG_EVENTS_OPEN }, ev.ctx); }
    }
    for (int i = 0; i < nsays; i++) {
        for (const char *c = says[i]; *c; c++)
            if (sse_byte(&s, *c) && ev.cb && ev.open) ev.cb(&(fig_events_t){ .what = FIG_EVENTS_SAID, .event = s.event, .data = s.text }, ev.ctx);
        free(says[i]);
    }
    nsays = 0;
    sse_free(&s);
    if (ev.cb && ev.open && (ev.over || offline)) over(0, FIG_ERR_NETWORK);
    ev.over = false;
}

static bool command(const char *cmd, const char *args, const char *line)
{
    if (strcmp(cmd, "http")) return false;
    char w[16] = "", m[96] = "", file[512] = "";
    int st = 0;
    sscanf(args, "%15s", w);
    if (!strcmp(w, "reply")) {
        if (sscanf(args, "%*s %95s %d %511s", m, &st, file) != 3 || nrules == RULES) { host_bad(line); return true; }
        int len = 0;
        char *b = strcmp(file, "-") ? read_file(file, &len) : calloc(1, 1);
        if (!b) { host_bad(line); return true; }
        int i = 0;
        for (; i < nrules; i++) if (!strcmp(rules[i].match, m)) break;
        if (i == nrules) nrules++; else free(rules[i].body);
        snprintf(rules[i].match, sizeof rules[i].match, "%s", m);
        rules[i].status = st; rules[i].body = b; rules[i].len = len;
    } else if (!strcmp(w, "fail")) {
        if (sscanf(args, "%*s %95s", m) != 1 || nrules == RULES) { host_bad(line); return true; }
        int i = 0;
        for (; i < nrules; i++) if (!strcmp(rules[i].match, m)) break;
        if (i == nrules) nrules++; else free(rules[i].body);
        snprintf(rules[i].match, sizeof rules[i].match, "%s", m);
        rules[i].status = 0; rules[i].body = NULL; rules[i].len = 0;
    } else if (!strcmp(w, "offline")) offline = strstr(args, "on") != NULL;
    else if (!strcmp(w, "hold")) hold = true;
    else if (!strcmp(w, "release")) hold = false;
    else if (!strcmp(w, "clear")) { for (int i = 0; i < nrules; i++) free(rules[i].body); nrules = 0; }
    else if (!strcmp(w, "say")) { const char *d = strstr(args, "say"); if (!say(d + 3 + strspn(d + 3, " "))) host_bad(line); }
    else if (!strcmp(w, "cut")) ev.over = true;
    else host_bad(line);
    return true;
}

static void report(void)
{
    if (requests) printf("http: %d request(s): %s\n", requests, log_);
    if (opened) printf("http: listened %d time(s)\n", opened);
}

static const host_ext_t EXT = { .name = "http", .command = command, .report = report };
HOST_EXT(EXT)

int fig_http_request(const fig_http_request_t *q, fig_http_cb cb, void *ctx)
{
    if (!q || !q->url || !q->url[0] || q->len < 0 || (q->len && !q->body) || q->nheaders < 0 || (q->nheaders && !q->headers)) return FIG_ERR_ARG;
    if (q->method && strcmp(q->method, "GET") && strcmp(q->method, "POST") && strcmp(q->method, "PUT") && strcmp(q->method, "PATCH") &&
        strcmp(q->method, "DELETE")) return FIG_ERR_ARG;
    if (strlen(q->url) >= FIG_HTTP_URL_MAX || q->len > FIG_HTTP_BODY_MAX || q->nheaders > FIG_HTTP_HEADERS_MAX) return FIG_ERR_TOO_BIG;
    for (int i = 0; i < q->nheaders; i++) {
        if (!q->headers[i].name || !q->headers[i].name[0] || !q->headers[i].value) return FIG_ERR_ARG;
        if (strlen(q->headers[i].name) + strlen(q->headers[i].value) + 2 > FIG_HTTP_HEADER_MAX) return FIG_ERR_TOO_BIG;
    }
    for (int i = 0; i < JOBS; i++) {
        if (jobs[i].id) continue;
        jobs[i].id = nextId++;
        jobs[i].cancelled = false;
        snprintf(jobs[i].url, sizeof jobs[i].url, "%s", q->url);
        jobs[i].cb = cb; jobs[i].ctx = ctx;
        jobs[i].at = host_now() + 0.3;
        requests++;
        keep(q);
        if (strstr(q->url, "key.json") && q->len > 2 && q->len < (int)sizeof lastKey && strncmp(lastKey, (const char *)q->body + 1, (size_t)q->len - 2)) {      // (a JSON text)
            memcpy(oldKey, lastKey, sizeof oldKey);
            snprintf(lastKey, sizeof lastKey, "%.*s", q->len - 2, (const char *)q->body + 1);
        }
        size_t l = strlen(log_);
        const char *m = strchr(q->url, '?');
        if (l < sizeof log_ - 80) snprintf(log_ + l, sizeof log_ - l, "%s%s %.*s (%d bytes)", l ? ", " : "", q->method ? q->method : "GET",
                                           (int)(m ? m - q->url : 60), q->url, q->len);
        return jobs[i].id;
    }
    return FIG_ERR_BUSY;
}
int fig_http_get(const char *url, int timeout_ms, fig_http_cb cb, void *ctx)
{
    return fig_http_request(&(fig_http_request_t){ .url = url, .timeout_ms = timeout_ms }, cb, ctx);
}

void fig_http_cancel(int id) { for (int i = 0; i < JOBS; i++) if (jobs[i].id == id) jobs[i].cancelled = true; }
bool fig_http_pending(int id) { for (int i = 0; i < JOBS; i++) if (id > 0 && jobs[i].id == id) return true; return false; }
bool fig_http_online(void) { return !offline; }

void fig__http_frame(void)
{
    if (hold) return;
    events_frame();
    double t = host_now();
    for (int i = 0; i < JOBS; i++) {
        if (!jobs[i].id || t < jobs[i].at) continue;
        fig_http_result_t r = { .id = jobs[i].id, .seconds = 0.3f };
        int k = -1;
        if (!offline) for (int j = 0; j < nrules; j++) if (strstr(jobs[i].url, rules[j].match)) k = j;
        cJSON *json = NULL;
        if (k >= 0 && rules[k].status) {
            r.status = rules[k].status; r.body = rules[k].body; r.len = rules[k].len;
            json = cJSON_ParseWithLength(r.body, r.len);
            r.json = json;
        }
        if (!r.status) r.error = offline ? FIG_ERR_OFFLINE : FIG_ERR_NETWORK;
        if (k < 0 && !offline) {                       // (the URL without its query, where keys usually go)
            const char *qm = strchr(jobs[i].url, '?');
            ESP_LOGW(TAG, "no scenario answer for %.*s (http reply MATCH STATUS FILE)", (int)(qm ? qm - jobs[i].url : (long)strlen(jobs[i].url)), jobs[i].url);
        }
        int id = jobs[i].id;
        fig_http_cb cb = jobs[i].cb; void *ctx = jobs[i].ctx; bool cancelled = jobs[i].cancelled;
        jobs[i].id = 0;
        if (!cancelled && cb) cb(&r, ctx);
        (void)id;
        if (json) cJSON_Delete(json);
    }
}
