// See sse.h. The data so far is at the start of .text, and the line being read right after it: a line of data only moves down
// over its "data: ".
#include "sse.h"

#include <string.h>

#include "esp_heap_caps.h"

static bool room(sse_t *s, int more)
{
    const int want = s->n + s->line + more + 2;              // (a line feed between two lines of data, and the end)
    if (want <= s->cap) return true;
    if (want > SSE_MAX) return false;
    int cap = s->cap ? s->cap * 2 : 256;
    while (cap < want) cap *= 2;
    if (cap > SSE_MAX) cap = SSE_MAX;
    char *const p = heap_caps_realloc(s->text, (size_t)cap, MALLOC_CAP_SPIRAM);
    if (!p) return false;
    s->text = p; s->cap = cap;
    return true;
}
static void again(sse_t *s)
{
    if (s->cap > 1024) { heap_caps_free(s->text); s->text = NULL; s->cap = 0; }
    s->event[0] = 0;
    s->n = s->line = 0;
    s->some = s->done = s->skip = false;
}
/// What follows "NAME:" in the line, with its one space gone; NULL: it's another's.
static const char *after(const sse_t *s, const char *name, int *n)
{
    const char *const l = s->text + s->n;
    const int k = (int)strlen(name);
    if (s->line < k + 1 || memcmp(l, name, (size_t)k) || l[k] != ':') return NULL;
    const int skip = k + 1 + (s->line > k + 1 && l[k + 1] == ' ');
    *n = s->line - skip;
    return l + skip;
}
bool sse_byte(sse_t *s, char c)
{
    int n;
    const char *v;
    if (s->done) again(s);
    if (c == '\r' || !c) return false;
    if (c != '\n') {
        if (s->skip) { s->line = 1; return false; }          // (only whether the line has something in it matters now)
        if (!room(s, 1)) { s->skip = true; s->n = 0; s->line = 1; return false; }
        s->text[s->n + s->line++] = c;
        return false;
    }
    if (!s->line) {                                          // an empty line: the event's end
        if (!s->some || s->skip) { again(s); return false; }
        s->text[s->n] = 0;
        return s->done = true;
    }
    if (s->skip) { s->line = 0; return false; }
    if ((v = after(s, "data", &n))) {
        char *const to = s->text + s->n + s->some;
        memmove(to, v, (size_t)n);                           // (at least "data:" further on, so there is room for the line feed)
        if (s->some) s->text[s->n++] = '\n';
        s->n += n;
        s->some = true;
    } else if ((v = after(s, "event", &n))) {
        if (n > (int)sizeof s->event - 1) n = (int)sizeof s->event - 1;
        memcpy(s->event, v, (size_t)n);
        s->event[n] = 0;
    }
    s->line = 0;
    return false;
}
void sse_free(sse_t *s) { heap_caps_free(s->text); memset(s, 0, sizeof *s); }
