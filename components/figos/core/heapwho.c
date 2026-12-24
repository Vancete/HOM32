// Who holds the memory: `heapwho [BYTES]` on the console lists the live blocks of that size and up (512) with the
// address that asked for each (tools/board/heapwho.py turns the addresses into source lines). Only in a build made with
// FIGOS_HEAPWHO=1: the linker sends every allocation through here (CMakeLists.txt), which costs 6 KB and some time.
#ifdef FIGOS_HEAPWHO
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "console.h"
#include "freertos/FreeRTOS.h"

#define N 500
#define LEAST 256
static struct { void *p; uint32_t n, by; } T[N];
static int lost;
static portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;

static void add(void *p, size_t n, void *by)
{
    if (!p || n < LEAST) return;
    portENTER_CRITICAL_SAFE(&mux);
    int i = 0;
    while (i < N && T[i].p && T[i].p != p) i++;
    if (i < N) { T[i].p = p; T[i].n = (uint32_t)n; T[i].by = (uint32_t)(uintptr_t)by; } else lost++;
    portEXIT_CRITICAL_SAFE(&mux);
}
static void drop(void *p)
{
    if (!p) return;
    portENTER_CRITICAL_SAFE(&mux);
    for (int i = 0; i < N; i++) if (T[i].p == p) { T[i].p = NULL; break; }
    portEXIT_CRITICAL_SAFE(&mux);
}
#define BY __builtin_return_address(0)
void *__real_malloc(size_t); void *__real_calloc(size_t, size_t); void *__real_realloc(void *, size_t); void __real_free(void *);
void *__real_heap_caps_malloc(size_t, uint32_t); void *__real_heap_caps_calloc(size_t, size_t, uint32_t);
void *__real_heap_caps_realloc(void *, size_t, uint32_t); void __real_heap_caps_free(void *);
void *__real_pvPortMalloc(size_t); void __real_vPortFree(void *);
void *__wrap_malloc(size_t n) { void *p = __real_malloc(n); add(p, n, BY); return p; }
void *__wrap_calloc(size_t a, size_t b) { void *p = __real_calloc(a, b); add(p, a * b, BY); return p; }
void *__wrap_realloc(void *o, size_t n) { drop(o); void *p = __real_realloc(o, n); add(p, n, BY); return p; }
void __wrap_free(void *p) { drop(p); __real_free(p); }
void *__wrap_heap_caps_malloc(size_t n, uint32_t c) { void *p = __real_heap_caps_malloc(n, c); add(p, n, BY); return p; }
void *__wrap_heap_caps_calloc(size_t a, size_t b, uint32_t c) { void *p = __real_heap_caps_calloc(a, b, c); add(p, a * b, BY); return p; }
void *__wrap_heap_caps_realloc(void *o, size_t n, uint32_t c) { drop(o); void *p = __real_heap_caps_realloc(o, n, c); add(p, n, BY); return p; }
void __wrap_heap_caps_free(void *p) { drop(p); __real_heap_caps_free(p); }
void *__wrap_pvPortMalloc(size_t n) { void *p = __real_pvPortMalloc(n); add(p, n, BY); return p; }
void __wrap_vPortFree(void *p) { drop(p); __real_vPortFree(p); }

static void cmd(const char *a, const char *b)
{
    (void)b;
    uint32_t least = a ? (uint32_t)atoi(a) : 512, sum = 0;
    for (int i = 0; i < N; i++) if (T[i].p && T[i].n >= least) { printf("@W %u %08x %08x\n", (unsigned)T[i].n, (unsigned)T[i].by, (unsigned)(uintptr_t)T[i].p); sum += T[i].n; }
    printf("@OK heapwho %u bytes in blocks of %u and up, %d not kept\n", (unsigned)sum, (unsigned)least, lost);
}
__attribute__((constructor)) static void start(void) { fig_console_add("heapwho", cmd); }
#endif
