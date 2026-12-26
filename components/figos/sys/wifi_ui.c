// Settings › Wi-Fi (design/os/wifi-setup.md): the network now, the ones in reach, the saved ones; a network's page (Join
// now, Disconnect, Forget); a password typed on the screen (sys/keyboard.c). The console's `wifi` command. Everything
// here runs on the frame loop; the service is core/net.c. A computer on the USB cable can add a network too (Improv).
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fig_os.h"
#include "fig_dialog.h"
#include "esp_heap_caps.h"
#include "figos.h"
#include "fig_list.h"
#include "keyboard.h"
#include "net.h"
#include "widgets.h"

#define NEARBY 12                        // the strongest networks in reach, at most
#define MAXR (NEARBY + NET_SAVED_MAX + 8)
extern const fig_screen_t FIG_SCREEN_WIFI, FIG_SCREEN_WIFI_NET;

// ----- rows: buttons, sub-headers, notes and cards -----

enum { R_BUTTON, R_SUB, R_NOTE, R_CARD };
typedef struct {
    fig_list_t L;
    int kind[MAXR], tag[MAXR];
    fig_button_t b[MAXR];
    char label[MAXR][96], sub[MAXR][112];
    const char *head;
    char headbuf[40];
    int n;
} rows_t;

static float card_title_h(const char *title)
{
    if (!title[0]) return 0;
    const fig_text_layer_t *t = fig_text_layer(&FIG_TYPE_TITLE_SMALL, title, 414 - 2 * FIG_PAD_SCREEN, 2, FIG_TEXT_LEFT);
    return (t ? t->box_h : 30) + FIG_SPACE_XXS;
}
static float card_h(const char *title, const char *body)
{
    const fig_text_layer_t *t = fig_text_layer(&FIG_TYPE_BODY_MEDIUM, body, 414 - 2 * FIG_PAD_SCREEN, 8, FIG_TEXT_LEFT);
    return FIG_PAD_SCREEN + card_title_h(title) + (t ? t->box_h : 30) + FIG_PAD_SCREEN;
}

static void rows_item(fig_list_t *L, int i, const fig_xf_t *f, float a, float w, float h, float r, bool pressed)
{
    rows_t *R = L->ctx;
    const fig_theme_t *th = fig_theme();
    if (i == 0) { fig_list_header(f, a, R->head, w / 2, 32); return; }
    switch (R->kind[i]) {
    case R_SUB: fig_list_subheader(f, a, R->label[i], 28, 32); break;
    case R_NOTE:
        // (the width rows_layout measured it at: the row's w can be narrower near the glass's edge)
        fig_layer(fig_text_layer(&FIG_TYPE_BODY_SMALL, R->label[i], 340 - 2 * FIG_SPACE_L, 8, FIG_TEXT_CENTER), f, (w - 340) / 2 + FIG_SPACE_L, FIG_SPACE_XS, th->onSurfaceVariant, a);
        break;
    case R_CARD:
        fig_rrect(f, 0, 0, w, h, r, th->surfaceContainer, a);          // (tag 2: a failure, its title in error)
        if (R->label[i][0]) fig_layer(fig_text_layer(&FIG_TYPE_TITLE_SMALL, R->label[i], w - 2 * FIG_PAD_SCREEN, 2, FIG_TEXT_LEFT), f, FIG_PAD_SCREEN, FIG_PAD_SCREEN,
                                      R->tag[i] == 2 ? th->error : th->onSurface, a);
        fig_layer(fig_text_layer(&FIG_TYPE_BODY_MEDIUM, R->sub[i], w - 2 * FIG_PAD_SCREEN, 8, FIG_TEXT_LEFT), f, FIG_PAD_SCREEN,
                  FIG_PAD_SCREEN + card_title_h(R->label[i]), th->onSurfaceVariant, a);
        break;
    default: fig_button_draw(f, a, &R->b[i], 0, 0, w, h, r, 1, pressed);
    }
}

static void rows_begin(rows_t *R, const char *head)
{
    R->n = 1; R->head = head; fig_list_footer_off(&R->L);
}
static int add(rows_t *R, int kind, int tag)
{
    if (R->n >= MAXR) return MAXR - 1;
    int i = R->n++;
    R->kind[i] = kind; R->tag[i] = tag;
    R->label[i][0] = R->sub[i][0] = 0;
    memset(&R->b[i], 0, sizeof R->b[i]);
    R->b[i].icon = -1;
    return i;
}
static void rows_layout(rows_t *R)
{
    fig_list_t *L = &R->L;
    L->n = R->n; L->draw = rows_item; L->ctx = R;
    L->h[0] = FIG_LIST_HEADER_H; L->w[0] = FIG_LIST_HEADER_W; L->r0[0] = 0;
    for (int i = 1; i < R->n; i++) {
        int k = R->kind[i];
        L->w[i] = k == R_NOTE ? 340 : FIG_ROW_W;
        L->r0[i] = k == R_SUB || k == R_NOTE ? 0 : k == R_CARD ? FIG_RADIUS_M : FIG_RADIUS_L;
        if (k == R_SUB) L->h[i] = 80;
        else if (k == R_NOTE) { const fig_text_layer_t *t = fig_text_layer(&FIG_TYPE_BODY_SMALL, R->label[i], 340 - 2 * FIG_SPACE_L, 8, FIG_TEXT_CENTER); L->h[i] = (int16_t)((t ? t->box_h : 40) + FIG_SPACE_M); }
        else if (k == R_CARD) L->h[i] = (int16_t)card_h(R->label[i], R->sub[i]);
        else { R->b[i].label = R->label[i]; R->b[i].sub = R->sub[i][0] ? R->sub[i] : NULL; L->h[i] = (int16_t)fig_button_height(&R->b[i], FIG_ROW_W); }
    }
    fig_list_reset(L, FIG_LIST_PAD_TOP, FIG_LIST_PAD_BOTTOM, false);
}
typedef struct { int anchor; float edge; bool up; } scroll_t;
static scroll_t scroll_of(fig_list_t *L) { return (scroll_t){ L->sl.anchor, L->sl.anchor_edge, L->sl.anchor_up }; }
static void scroll_to(fig_list_t *L, scroll_t s) { if (s.anchor < L->n) { L->sl.anchor = s.anchor; L->sl.anchor_edge = s.edge; L->sl.anchor_up = s.up; } }

static void wait_str(float s, char *out, size_t n)
{
    int k = (int)ceilf(s);
    if (k >= 60) snprintf(out, n, TR("next try in %d min"), (k + 59) / 60);
    else snprintf(out, n, TR("next try in %d s"), k);
}

/// The current network's state in words, for its row and its page.
static void state_words(const net_status_t *st, char *out, size_t n)
{
    char w[32];
    switch (st->state) {
    case NET_UP: snprintf(out, n, TR("Connected")); break;
    case NET_JOINING: snprintf(out, n, TR("Connecting")); break;
    case NET_WAITING: wait_str(st->retry_in, w, sizeof w); snprintf(out, n, "%s · %s", net_why_str(st->why), w); break;
    default: snprintf(out, n, TR("No network saved"));
    }
}
static int status_hash(const net_status_t *st)
{
    int h = st->state * 131 + st->slot * 17 + st->why * 7 + net_saved_count();
    if (st->state == NET_WAITING) h = h * 31 + (int)ceilf(st->retry_in >= 60 ? ceilf(st->retry_in / 60) * 1000 : st->retry_in);
    for (const char *s = st->ssid; *s; s++) h = h * 33 + *s;
    return h;
}

// ----- Settings › Wi-Fi -----

static rows_t *Wp;
static int wShown;
static int netShown;                     // the saved slot a network's page shows
enum { T_CURRENT = 1, T_RETRY = 2, T_AGAIN = 3, T_AP = 10, T_SAVED = 100 };

static net_ap_t *near_;                  // NEARBY of them; the scan's while it runs, freed with the page after it
static int found = -1;                   // how many; NET_SCAN_PENDING, or -1: it couldn't look
static bool joining, waitJoin;           // a network tried from here; a scan to start once the join under way has ended
static char tried[33];                   // its name, for the row that says how it went
static bool triedSecure;
static const char *failed;               // why it wasn't joined (NULL: nothing to say)

static void look(void)
{
    if (found == NET_SCAN_PENDING || joining) return;
    if (!near_) near_ = heap_caps_calloc(NEARBY, sizeof *near_, MALLOC_CAP_SPIRAM);
    net_status_t st;
    net_status(&st);
    waitJoin = st.state == NET_JOINING;                    // (the radio can't look around while it joins)
    found = near_ && !waitJoin && net_scan_begin(near_, NEARBY) ? NET_SCAN_PENDING : -1;
}

static void wifi_fill(void)
{
    rows_t *R = Wp;
    net_status_t st;
    net_status(&st);
    rows_begin(R, "Wi-Fi");
    int i;
    if (joining || failed) {             // the network just tried: under way, or why not (a tap: the password again)
        i = add(R, R_BUTTON, joining ? T_CURRENT : T_RETRY);
        R->b[i].icon = FIG_ICON_WIFI;
        snprintf(R->label[i], sizeof R->label[i], "%s", tried);
        snprintf(R->sub[i], sizeof R->sub[i], "%s", joining ? TR("Connecting") : failed);
        R->b[i].sub_role = joining ? 0 : 2;
    }
    if (!joining && !(failed && st.state == NET_NONE)) {
        i = add(R, R_BUTTON, T_CURRENT);
        bool up = st.state == NET_UP;
        R->b[i].icon = st.state == NET_NONE ? FIG_ICON_WIFI_OFF : FIG_ICON_WIFI;
        snprintf(R->label[i], sizeof R->label[i], "%s", st.state == NET_NONE ? TR("Not connected") : st.ssid[0] ? st.ssid : "Wi-Fi");
        if (st.state == NET_NONE) snprintf(R->sub[i], sizeof R->sub[i], TR("Pick a network"));
        else state_words(&st, R->sub[i], sizeof R->sub[i]);
        R->b[i].kind = up ? FIG_BTN_TONAL : FIG_BTN_CONTAINER;
        R->b[i].trailing = up ? FIG_TRAIL_CHECK : FIG_TRAIL_NONE;
        R->b[i].sub_role = st.state == NET_WAITING ? 2 : 0;
    }
    char s[33];
    if (!joining) {
        int head = add(R, R_SUB, -1), rows = 0;
        for (int k = 0; k < found; k++) {
            if (!strcmp(near_[k].ssid, st.ssid)) continue;                 // (the one joined is the row above)
            if (failed && !strcmp(near_[k].ssid, tried)) continue;
            i = add(R, R_BUTTON, T_AP + k); rows++;
            R->b[i].icon = near_[k].secure ? FIG_ICON_LOCK : FIG_ICON_WIFI;
            snprintf(R->label[i], sizeof R->label[i], "%s", near_[k].ssid);
            snprintf(R->sub[i], sizeof R->sub[i], "%s%s", net_saved_find(near_[k].ssid) >= 0 ? TR("Saved · ") : near_[k].secure ? "" : TR("Open · "),
                     near_[k].rssi >= -60 ? TR("Strong") : near_[k].rssi >= -72 ? TR("Good") : TR("Weak"));
        }
        snprintf(R->label[head], sizeof R->label[head], "%s", found == NET_SCAN_PENDING || waitJoin ? TR("Looking for networks") :
                 found < 0 ? TR("Couldn't look around") : rows ? TR("In reach") : TR("No other network"));
        if (found != NET_SCAN_PENDING && !waitJoin) {
            i = add(R, R_BUTTON, T_AGAIN);
            R->b[i].icon = FIG_ICON_REFRESH;
            snprintf(R->label[i], sizeof R->label[i], TRC("wifi", "Look again"));
        }
    }
    int n = net_saved_count();
    for (int k = 0, first = 1; k < n; k++) {                               // the saved ones that aren't in the lists above
        bool shown = k == st.slot;
        if (!net_saved_at(k, s, NULL)) continue;
        for (int j = 0; j < found && !joining; j++) shown |= !strcmp(near_[j].ssid, s);
        if (shown) continue;
        if (first) { i = add(R, R_SUB, -1); snprintf(R->label[i], sizeof R->label[i], TR("Saved")); first = 0; }
        i = add(R, R_BUTTON, T_SAVED + k);
        R->b[i].icon = FIG_ICON_WIFI;
        snprintf(R->label[i], sizeof R->label[i], "%s", s);
        snprintf(R->sub[i], sizeof R->sub[i], "%s", joining || found < 0 ? TR("Saved") : TR("Not in reach"));
    }
    rows_layout(R);
    wShown = status_hash(&st);
}
static void wifi_enter(void)
{
    if (!Wp) Wp = heap_caps_calloc(1, sizeof(rows_t), MALLOC_CAP_SPIRAM);
    if (!Wp) return;                     // (no memory left: the screen stays blank, and back works)
    failed = NULL;
    look();
    wifi_fill();
}
static void wifi_step(float dt)
{
    if (!Wp) return;
    net_status_t st;
    net_status(&st);
    bool fill = status_hash(&st) != wShown;
    if (waitJoin && !joining && st.state != NET_JOINING) { waitJoin = false; look(); fill = true; }
    const int k = found == NET_SCAN_PENDING ? net_scan_poll() : NET_SCAN_PENDING;
    if (k != NET_SCAN_PENDING) { found = k; fill = true; }
    if (fill) { scroll_t s = scroll_of(&Wp->L); wifi_fill(); scroll_to(&Wp->L, s); }
    fig_list_step(&Wp->L, dt);
}
static void wifi_draw(const fig_xf_t *f, float a) { if (Wp) fig_list_draw(&Wp->L, f, a); }
static void wifi_press(float x, float y, bool d) { if (Wp) fig_list_press(&Wp->L, x, y, d); }

/// `tried` with that password: why not, or NULL when it's under way (fig__wifi_frame says how it ended).
static const char *join(const char *pass, void *ctx)
{
    (void)ctx;
    if (strlen(pass) == 64 && strspn(pass, "0123456789abcdefABCDEF") != 64) return TR("63 characters at most");   // (64: the key itself, in hex)
    net_try_clear();
    if (joining || !net_try(tried, pass)) return TR("Busy, try again");
    joining = true; failed = NULL;
    if (Wp) wifi_fill();
    return NULL;
}
static void ask_password(void)
{
    fig_keyboard_open(&(fig_keyboard_t){ .title = tried, .hint = TR("Password"), .action = TR("Connect"), .min = 8, .max = 64,
                                         .too_short = TR("Use at least 8"), .secret = true, .submit = join });
}
static void wifi_tap(float x, float y)
{
    int i = Wp ? fig_list_hit(&Wp->L, x, y) : -1;
    if (i < 1 || Wp->kind[i] != R_BUTTON) return;
    int t = Wp->tag[i];
    net_status_t st;
    net_status(&st);
    if (t == T_AGAIN) { fig_sfx(FIG_SFX_CLICK); look(); wifi_fill(); return; }
    if (t == T_RETRY) { fig_sfx(FIG_SFX_CLICK); if (triedSecure) ask_password(); else { failed = join("", NULL); wifi_fill(); } return; }
    if (t >= T_AP && t < T_AP + NEARBY) {
        const net_ap_t *ap = &near_[t - T_AP];
        fig_sfx(FIG_SFX_CLICK);
        int slot = net_saved_find(ap->ssid);
        if (slot < 0) {
            snprintf(tried, sizeof tried, "%s", ap->ssid);
            triedSecure = ap->secure; failed = NULL;
            if (ap->secure) ask_password(); else { failed = join("", NULL); wifi_fill(); }
            return;
        }
        t = T_SAVED + slot;
    } else fig_sfx(FIG_SFX_CLICK);
    int slot = t == T_CURRENT ? st.slot : t - T_SAVED;
    if (slot < 0 || joining) return;     // (nothing joined, or one being tried: a fact, not a page)
    netShown = slot;
    fig_nav_push(&FIG_SCREEN_WIFI_NET, FIG_ENTER_PUSH);
}
static bool wifi_drag(int p, int axis, float dx, float dy, float v) { return Wp ? fig_list_drag(&Wp->L, p, axis, dy) : false; }
const fig_screen_t FIG_SCREEN_WIFI = { .name = "wi-fi", .time = true, .enter = wifi_enter, .step = wifi_step, .draw = wifi_draw,
                                       .press = wifi_press, .tap = wifi_tap, .drag = wifi_drag };

// ----- a saved network's page -----

static rows_t *Np;
static char netSsid[33];
static int nShown;
static void ip_str(uint32_t ip, char *out, size_t n) { snprintf(out, n, "%u.%u.%u.%u", (unsigned)(ip & 0xff), (unsigned)(ip >> 8 & 0xff), (unsigned)(ip >> 16 & 0xff), (unsigned)(ip >> 24)); }

static void net_fill(void)
{
    rows_t *R = Np;
    net_status_t st;
    net_status(&st);
    snprintf(R->headbuf, sizeof R->headbuf, "%s", netSsid);
    rows_begin(R, R->headbuf);
    bool current = st.slot == netShown;
    int i = add(R, R_CARD, current && st.state == NET_WAITING ? 2 : 1);
    if (current && st.state == NET_UP) {
        uint32_t ip;
        char a[20];
        net_addr(&ip, NULL, NULL);
        ip_str(ip, a, sizeof a);
        snprintf(R->label[i], sizeof R->label[i], TR("Connected"));
        snprintf(R->sub[i], sizeof R->sub[i], TR("Address %s\nSignal %d dBm"), a, net_rssi());
    } else if (current && st.state == NET_WAITING) {
        char w[32];
        wait_str(st.retry_in, w, sizeof w);
        snprintf(R->label[i], sizeof R->label[i], "%s", net_why_str(st.why));
        w[0] = (char)(w[0] - 'a' + 'A');         // ("Next try in 30 s")
        snprintf(R->sub[i], sizeof R->sub[i], "%s%s.", st.why == NET_WHY_PASSWORD ? TR("The network refused the password. ") :
                 st.why == NET_WHY_NOT_FOUND ? TR("The network isn't in range. ") : "", w);
    } else if (current) {
        snprintf(R->label[i], sizeof R->label[i], TR("Connecting"));
        snprintf(R->sub[i], sizeof R->sub[i], TR("Joining this network now."));
    } else {
        snprintf(R->label[i], sizeof R->label[i], TR("Saved"));
        snprintf(R->sub[i], sizeof R->sub[i], TR("Joined when the networks above it in the list fail three times in a row."));
    }
    if (!current || st.state == NET_WAITING) {
        i = add(R, R_BUTTON, 1);
        R->b[i].icon = FIG_ICON_WIFI;
        snprintf(R->label[i], sizeof R->label[i], current ? TR("Try now") : TR("Join now"));
    }
    if (current) {
        i = add(R, R_BUTTON, 2);
        R->b[i].icon = FIG_ICON_WIFI_OFF;
        snprintf(R->label[i], sizeof R->label[i], st.state == NET_UP ? TR("Disconnect") : TR("Stop trying"));
        snprintf(R->sub[i], sizeof R->sub[i], TR("Until you join one, or a restart"));
    }
    fig_list_footer(&R->L, -1, TR("Forget"), false);
    rows_layout(R);
    nShown = status_hash(&st);
}
static void netpage_enter(void)
{
    if (!Np) Np = heap_caps_calloc(1, sizeof(rows_t), MALLOC_CAP_SPIRAM);
    if (!net_saved_at(netShown, netSsid, NULL)) netSsid[0] = 0;
    if (Np) net_fill();
}
static void netpage_step(float dt)
{
    if (!Np) return;
    if (net_saved_find(netSsid) != netShown) {       // forgotten, or the list moved: find it, or leave
        int k = net_saved_find(netSsid);
        if (k < 0) { if (fig_nav_top() == &FIG_SCREEN_WIFI_NET) fig_nav_back(); return; }
        netShown = k;
    }
    net_status_t st;
    net_status(&st);
    if (status_hash(&st) != nShown) { scroll_t s = scroll_of(&Np->L); net_fill(); scroll_to(&Np->L, s); }
    fig_list_step(&Np->L, dt);
}
static void netpage_draw(const fig_xf_t *f, float a) { if (Np) fig_list_draw(&Np->L, f, a); }
static void netpage_press(float x, float y, bool d) { if (Np) fig_list_press(&Np->L, x, y, d); }
static void forget_yes(void *ctx)
{
    (void)ctx;
    int k = net_saved_find(netSsid);
    if (k < 0 || !net_forget(k)) return;
    fig_nav_back();
    fig_confirm_show(true, TR("Forgotten"), NULL);
}
static void netpage_tap(float x, float y)
{
    int i = Np ? fig_list_hit(&Np->L, x, y) : -1;
    if (i == FIG_LIST_FOOTER) {
        fig_sfx(FIG_SFX_CLICK);
        char t[64];
        snprintf(t, sizeof t, TR("Forget %s?"), netSsid);
        fig_alert_open(&(fig_alert_t){ .icon = FIG_ICON_CLOSE, .title = t, .text = TR("The device leaves this network and won't join it again."), .on_confirm = forget_yes });
        return;
    }
    if (i < 1 || Np->kind[i] != R_BUTTON) return;
    fig_sfx(FIG_SFX_CLICK);
    if (Np->tag[i] == 2) { net_disconnect(); return; }
    net_status_t st;
    net_status(&st);
    if (st.slot == netShown) net_retry_now(); else net_join_saved(netShown);
}
static bool netpage_drag(int p, int axis, float dx, float dy, float v) { return Np ? fig_list_drag(&Np->L, p, axis, dy) : false; }
const fig_screen_t FIG_SCREEN_WIFI_NET = { .name = "wi-fi network", .time = true, .enter = netpage_enter, .step = netpage_step,
                                           .draw = netpage_draw, .press = netpage_press, .tap = netpage_tap, .drag = netpage_drag };

// ----- the frame loop's part, and the console -----

static void cmd_wifi(const char *a, const char *b);
static volatile int want;                // a console request, done on the frame loop
static volatile int wantArg;
enum { W_NONE, W_OPEN, W_OFF, W_FORGET, W_RETRY, W_JOIN };

/// The screen stays on while a network picked here is being joined (30 s at most: net.c's TRY_S).
bool fig__wifi_keep_on(void) { return joining && fig_nav_on_stack(&FIG_SCREEN_WIFI); }

void fig__wifi_frame(void)
{
    static bool init;
    if (!init) { init = true; fig_console_add("wifi", cmd_wifi); }
    net_frame();
    fig__keyboard_frame(false);
    if (joining) {                       // the network tried from the list: how it ended (also with the page left)
        net_why_t why;
        net_try_t t = net_try_state(&why, NULL);
        if (t != NET_TRY_RUNNING && t != NET_TRY_SAVING) {
            joining = false;
            bool here = fig_nav_showing(&FIG_SCREEN_WIFI);
            failed = t == NET_TRY_OK ? NULL : net_why_str(why);
            net_try_clear();
            if (here) { fig_sfx(failed ? FIG_SFX_FAILURE : FIG_SFX_SUCCESS); if (!failed) fig_confirm_show(true, TR("Connected"), NULL); }
            if (Wp) { if (found < 0) look(); wifi_fill(); }
        }
    }
    if (!fig_nav_on_stack(&FIG_SCREEN_WIFI) && !joining && !fig_nav_moving()) {   // closed: its rows go, and the list once no scan writes it
        if (Wp) { heap_caps_free(Wp); Wp = NULL; }
        if (Np && !fig_nav_on_stack(&FIG_SCREEN_WIFI_NET)) { heap_caps_free(Np); Np = NULL; }
        if (near_ && net_scan_poll() != NET_SCAN_PENDING) { heap_caps_free(near_); near_ = NULL; found = -1; }
    }
    int w = want;
    if (!w) return;
    want = W_NONE;
    if (w == W_OPEN) {
        fig_dialogs_close_now();
        fig_nav_jump(NULL);
        fig_nav_push(&FIG_SCREEN_WIFI, FIG_ENTER_PUSH);
    } else if (w == W_OFF) net_disconnect();
    else if (w == W_FORGET) printf(net_forget(wantArg) ? "@OK wifi forget %d\n" : "@ERR wifi forget %d\n", wantArg);
    else if (w == W_RETRY) net_retry_now();
    else if (w == W_JOIN) net_join_saved(wantArg);
}

#ifdef HOST
extern void net_host_sim(const char *what);
#endif
static void cmd_wifi(const char *a, const char *b)
{
    char buf[120];
    if (a && !b && strchr(a, ' ')) {                     // (the simulator hands the words as one: split the first off)
        snprintf(buf, sizeof buf, "%s", a);
        char *sp = strchr(buf, ' ');
        *sp = 0; a = buf; b = sp + 1;
    }
    if (a && !strcmp(a, "scan")) { net_scan_print(); return; }
    if (a && (!strcmp(a, "radio") || !strcmp(a, "bssid") || !strcmp(a, "txp"))) { net_radio_cmd(a, b); return; }
    if (!a || !strcmp(a, "status")) {
        net_status_t st;
        net_status(&st);
        static const char *const S[] = { "none", "joining", "up", "waiting" };
        printf("@OK wifi {\"state\": \"%s\", \"slot\": %d, \"saved\": %d, \"why\": %d, \"retry_in\": %.0f, \"fails\": %d}\n",
               S[st.state], st.slot, net_saved_count(), st.why, st.retry_in, st.fails);
        return;
    }
    if (!strcmp(a, "open")) want = W_OPEN;
    else if (!strcmp(a, "off")) want = W_OFF;
    else if (!strcmp(a, "retry")) want = W_RETRY;
    else if ((!strcmp(a, "forget") || !strcmp(a, "join")) && b) {
        int k = atoi(b);
        if (k < 0 || k >= net_saved_count()) { printf("@ERR wifi %s: no saved network %d\n", a, k); return; }
        wantArg = k; want = a[0] == 'f' ? W_FORGET : W_JOIN;
        if (want == W_FORGET) return;
    }
#ifdef HOST
    else if (!strcmp(a, "sim") && b) { net_host_sim(b); printf("@OK wifi sim\n"); return; }
#endif
    else { printf("@ERR wifi: status | open | off | retry | join N | forget N\n"); return; }
    printf("@OK wifi %s\n", a);
}

