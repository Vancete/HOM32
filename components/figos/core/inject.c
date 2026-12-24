// Input played from the console (inject.h).
#include "fig_os.h"
#include "inject.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "console.h"
#include "esp_timer.h"
#include "gfx.h"

static volatile int64_t t0, us;
static volatile int xy[4];
static volatile bool held, waiting;           // in down/move: the finger stays until in up; a gesture whose clock starts
                                              // at the frame that first reads it
static volatile int64_t iv[INJ_BUTTONS][2][2];   // two scripted presses each (start, end in us)
static volatile bool down[INJ_BUTTONS];

static void touch(int x0, int y0, int x1, int y1, float secs)
{
    held = false;
    xy[0] = x0; xy[1] = y0; xy[2] = x1; xy[3] = y1;
    us = (int64_t)(secs * 1e6f); t0 = 0; waiting = true;
}

bool inject_button(int b)
{
    if (down[b]) return true;
    int64_t t = esp_timer_get_time();
    for (int i = 0; i < 2; i++) if (iv[b][i][1] && t >= iv[b][i][0] && t < iv[b][i][1]) return true;
    return false;
}

bool inject_active(void)
{
    if (held || waiting || t0) return true;
    int64_t t = esp_timer_get_time();
    for (int b = 0; b < INJ_BUTTONS; b++) {
        if (down[b]) return true;
        for (int i = 0; i < 2; i++) if (iv[b][i][1] && t < iv[b][i][1]) return true;
    }
    return false;
}

int inject_touch(int *x, int *y)
{
    if (held) { *x = xy[0]; *y = xy[1]; return 1; }
    if (waiting) { waiting = false; t0 = esp_timer_get_time(); *x = xy[0]; *y = xy[1]; return 1; }
    if (!t0) return -1;
    int64_t t = esp_timer_get_time() - t0;
    bool moves = xy[0] != xy[2] || xy[1] != xy[3];
    if (t > us + (moves ? 0 : 50000)) { t0 = 0; return 0; }
    float k = us ? (float)(t < us ? t : us) / us : 1;
    *x = xy[0] + (int)((xy[2] - xy[0]) * k); *y = xy[1] + (int)((xy[3] - xy[1]) * k);
    return 1;
}

static bool ok(float *f, int n, int secs_at)
{
    for (int i = 0; i < n; i++) {
        if (!isfinite(f[i])) return false;
        float hi = i == secs_at ? 60 : FIG_W - 1;
        f[i] = f[i] < 0 ? 0 : f[i] > hi ? hi : f[i];
    }
    return true;
}

static void cmd_in(const char *a, const char *rest)
{
    char w[2][16] = { "", "" };
    float f[5] = { 0 };
    const char *r = rest ? rest : "";
    if (!a) { printf("@ERR in tap|hold|drag|swipe|down|move|up|button …\n"); return; }
    if (!strcmp(a, "tap") || !strcmp(a, "hold")) {
        int n = sscanf(r, "%f %f %f", &f[0], &f[1], &f[2]);
        if (n < 2 || !ok(f, n, 2)) { printf("@ERR in %s X Y [S]\n", a); return; }
        touch((int)f[0], (int)f[1], (int)f[0], (int)f[1], n == 3 ? f[2] : a[0] == 't' ? 0.1f : 1.0f);
    } else if (!strcmp(a, "drag")) {
        if (sscanf(r, "%f %f %f %f %f", &f[0], &f[1], &f[2], &f[3], &f[4]) != 5 || !ok(f, 5, 4)) { printf("@ERR in drag X0 Y0 X1 Y1 S\n"); return; }
        touch((int)f[0], (int)f[1], (int)f[2], (int)f[3], f[4]);
    } else if (!strcmp(a, "swipe")) {
        // across the middle, as the simulator's: in 466ths of the panel
        static const struct { const char *d; int x0, y0, x1, y1; } S[] = {
            { "up", 233, 380, 233, 100 }, { "down", 233, 100, 233, 380 }, { "left", 380, 233, 100, 233 },
            { "right", 100, 233, 380, 233 }, { "back", 12, 233, 400, 233 } };
        sscanf(r, "%15s", w[0]);
        int k = -1;
        for (int i = 0; i < 5; i++) if (!strcmp(w[0], S[i].d)) k = i;
        if (k < 0) { printf("@ERR in swipe up|down|left|right|back\n"); return; }
#define P(v) ((v) * FIG_W / 466)
        touch(P(S[k].x0), P(S[k].y0), P(S[k].x1), P(S[k].y1), 0.25f);
#undef P
    } else if (!strcmp(a, "down") || !strcmp(a, "move")) {
        if (sscanf(r, "%f %f", &f[0], &f[1]) != 2 || !ok(f, 2, -1)) { printf("@ERR in %s X Y\n", a); return; }
        xy[0] = xy[2] = (int)f[0]; xy[1] = xy[3] = (int)f[1];
        held = true; waiting = false; t0 = esp_timer_get_time(); us = 0;
    } else if (!strcmp(a, "up")) {
        held = false; t0 = 0; waiting = false;
    } else if (!strcmp(a, "button")) {
        sscanf(r, "%15s %15s", w[0], w[1]);
        int b = !strcmp(w[0], "top") ? INJ_TOP : !strcmp(w[0], "bottom") ? INJ_BOTTOM : !strcmp(w[0], "side") ? INJ_SIDE : -1;
        int64_t t = esp_timer_get_time() + 20000;
        if (b >= 0) memset((void *)iv[b], 0, sizeof iv[b]);
        if (b >= 0 && !strcmp(w[1], "down")) down[b] = true;
        else if (b >= 0 && !strcmp(w[1], "up")) down[b] = false;
        else if (b >= 0 && !strcmp(w[1], "press")) { iv[b][0][0] = t; iv[b][0][1] = t + 80000; }
        else if (b >= 0 && !strcmp(w[1], "hold")) { iv[b][0][0] = t; iv[b][0][1] = t + 800000; }
        else if (b >= 0 && !strcmp(w[1], "double")) { iv[b][0][0] = t; iv[b][0][1] = t + 80000; iv[b][1][0] = t + 200000; iv[b][1][1] = t + 280000; }
        else { printf("@ERR in button top|bottom|side down|up|press|hold|double\n"); return; }
    } else { printf("@ERR in: unknown %s\n", a); return; }
    printf("@OK in %s\n", a);
}

static void cmd_drag(const char *a, const char *b)
{
    int x0, y0, x1, y1; float secs = 0.3f;
    if (!a || !b || sscanf(b, "%d %d %d %f", &y0, &x1, &y1, &secs) < 3) { printf("@ERR drag x0 y0 x1 y1 [secs]\n"); return; }
    x0 = atoi(a);
    touch(x0, y0, x1, y1, secs);
    printf("@OK drag\n");
}

static void cmd_tap(const char *a, const char *b)
{
    if (!a || !b) { printf("@ERR tap x y\n"); return; }
    touch(atoi(a), atoi(b), atoi(a), atoi(b), 0.06f);
    printf("@OK tap\n");
}

void inject_register(void)
{
    fig_console_add("in", cmd_in);
    fig_console_add("tap", cmd_tap);
    fig_console_add("drag", cmd_drag);
}
