// net.h in the simulator: Wi-Fi as the scenario plays it (`console wifi sim WORD`), the saved networks in the harness's
// settings (core/net_saved.c, the board's code).
//   console wifi sim up | joining | wrong-password | not-found | lost   the saved network's state
//   console wifi sim no-scan                                            the next search for networks fails
// A tried network joins 1.5 s later, unless the password has "wrong" in it (refused) or its name is "Nowhere" (not found). A
// search takes a second.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "net.h"

extern double host_now(void);

static struct {
    net_state_t state;
    net_why_t why;
    double retry_at, try_at;
    int slot, fails;
    bool left, noScan;
    double scan_at;
    net_ap_t *scan;
    int scan_max;
    net_try_t try_state;
    net_why_t try_why;
    char try_ssid[33], try_pass[65];
} N = { .state = NET_UP };

void net_start(void) {}
bool net_up(void) { return N.state == NET_UP; }
void net_addr(uint32_t *ip, uint32_t *mask, uint32_t *gw)
{
    // the scenario's network: 192.168.1.42/24
    bool up = net_up();
    if (ip) *ip = up ? 0x2a01a8c0 : 0;
    if (mask) *mask = up ? 0x00ffffff : 0;
    if (gw) *gw = up ? 0x0101a8c0 : 0;
}
int net_rssi(void) { return net_up() ? -55 : 0; }
int net_joins(void) { return 1; }
bool net_rejoin(const char *why) { (void)why; return false; }
bool net_wait(int ms) { (void)ms; return net_up(); }

void net_status(net_status_t *s)
{
    memset(s, 0, sizeof *s);
    int n = net_saved_count();
    s->slot = N.try_state == NET_TRY_RUNNING || N.left ? -1 : n ? N.slot : -1;
    if (s->slot >= 0) net_saved_at(s->slot, s->ssid, NULL);
    if (N.try_state == NET_TRY_RUNNING) { snprintf(s->ssid, sizeof s->ssid, "%s", N.try_ssid); s->state = NET_JOINING; return; }
    if (!n || N.left) { s->state = NET_NONE; s->ssid[0] = 0; return; }
    s->state = N.state;
    s->why = N.why;
    s->fails = N.fails;
    if (N.state == NET_WAITING) { s->retry_in = (float)(N.retry_at - host_now()); if (s->retry_in < 0) s->retry_in = 0; }
}
void net_retry_now(void) { if (N.state == NET_WAITING) N.retry_at = host_now(); }
void net_join_saved(int slot) { if (slot >= 0 && slot < net_saved_count()) { N.slot = slot; N.state = NET_UP; N.why = NET_WHY_NONE; N.left = false; } }
bool net_disconnect(void) { if (N.state == NET_NONE) return false; N.left = true; N.state = NET_NONE; return true; }
bool net_forget(int slot)
{
    bool ok = net_saved_forget(slot);
    if (ok && slot == N.slot) { N.slot = 0; N.state = net_saved_count() ? NET_UP : NET_NONE; }
    else if (ok && slot < N.slot) N.slot--;
    return ok;
}

bool net_try(const char *ssid, const char *pass)
{
    size_t ls = ssid ? strlen(ssid) : 0, lp = pass ? strlen(pass) : 0;
    if (ls < 1 || ls > 32 || (lp && (lp < 8 || lp > 64)) || N.try_state == NET_TRY_RUNNING || N.try_state == NET_TRY_SAVING) return false;
    snprintf(N.try_ssid, sizeof N.try_ssid, "%s", ssid);
    snprintf(N.try_pass, sizeof N.try_pass, "%s", pass ? pass : "");
    N.try_state = NET_TRY_RUNNING;
    N.try_at = host_now() + 1.5;
    return true;
}
net_try_t net_try_state(net_why_t *why, char ssid[33])
{
    if (why) *why = N.try_why;
    if (ssid) snprintf(ssid, 33, "%s", N.try_ssid);
    return N.try_state;
}
void net_try_clear(void) { if (N.try_state == NET_TRY_OK || N.try_state == NET_TRY_FAILED) N.try_state = NET_TRY_IDLE; }

int net_scan(net_ap_t *out, int max)
{
    static const net_ap_t A[] = { { "Home-5G", -48, true }, { "Studio", -63, true }, { "Café <Lobby> & \"Guests\"", -70, false }, { "Neighbour", -82, true } };
    int n = 0;
    for (int i = 0; i < (int)(sizeof A / sizeof A[0]) && n < max; i++) out[n++] = A[i];
    return n;
}
bool net_scan_begin(net_ap_t *out, int max)
{
    if (N.scan) return false;
    N.scan = out; N.scan_max = max; N.scan_at = host_now() + 1;
    return true;
}
int net_scan_poll(void)
{
    static int found = -1;
    if (!N.scan) return found;
    if (host_now() < N.scan_at) return NET_SCAN_PENDING;
    found = N.noScan ? -1 : net_scan(N.scan, N.scan_max);
    N.noScan = false; N.scan = NULL;
    return found;
}
void net_radio_cmd(const char *what, const char *arg) { (void)what; (void)arg; printf("@OK wifi radio (simulator: no radio)\n"); }
void net_scan_print(void)                // (the console's wifi scan: the same networks, one node each)
{
    net_ap_t a[8];
    int n = net_scan(a, 8);
    for (int i = 0; i < n; i++) printf("@SCAN 02:00:00:00:00:%02x ch %d rssi %d %s\n", i, 1 + 5 * (i % 3), a[i].rssi, a[i].ssid);
    printf("@OK wifi scan\n");
}

void net_frame(void)
{
    double t = host_now();
    if (N.state == NET_WAITING && t >= N.retry_at) N.state = NET_JOINING;
    if (N.try_state == NET_TRY_RUNNING && t >= N.try_at) {
        if (strstr(N.try_pass, "wrong")) { N.try_state = NET_TRY_FAILED; N.try_why = NET_WHY_PASSWORD; }
        else if (!strcmp(N.try_ssid, "Nowhere")) { N.try_state = NET_TRY_FAILED; N.try_why = NET_WHY_NOT_FOUND; }
        else { N.try_state = NET_TRY_SAVING; N.try_why = NET_WHY_NONE; }
    }
    if (N.try_state == NET_TRY_SAVING) {
        net_saved_add(N.try_ssid, N.try_pass);
        memset(N.try_pass, 0, sizeof N.try_pass);
        N.slot = 0; N.left = false; N.state = NET_UP; N.why = NET_WHY_NONE; N.fails = 0;
        N.try_state = NET_TRY_OK;
    }
    if (N.try_state == NET_TRY_FAILED) memset(N.try_pass, 0, sizeof N.try_pass);
}

void net_host_sim(const char *w)
{
    if (!strcmp(w, "up")) { N.state = NET_UP; N.why = NET_WHY_NONE; N.fails = 0; }
    else if (!strcmp(w, "joining")) N.state = NET_JOINING;
    else if (!strcmp(w, "wrong-password") || !strcmp(w, "not-found") || !strcmp(w, "lost")) {
        N.state = NET_WAITING;
        N.why = w[0] == 'w' ? NET_WHY_PASSWORD : w[0] == 'n' ? NET_WHY_NOT_FOUND : NET_WHY_OTHER;
        N.fails++;
        N.retry_at = host_now() + (N.fails > 1 ? 120 : 30);
    }
    else if (!strcmp(w, "no-scan")) N.noScan = true;
}
