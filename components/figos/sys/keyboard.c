// See keyboard.h. Four rows under a field: three of characters, then the page key, the space and the eraser. One
// function places the keys, for drawing and for the finger, so the two can't drift; the keys of a row touch each other
// there (a finger between two gets the nearer one). The square glass has wider rows than the round one.
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "fig_os.h"
#include "figos.h"
#include "keyboard.h"
#include "text_fonts.h"
#include "widgets.h"

enum { LOWER, UPPER, NUMBERS, LAST_PAGE, PAGES, CODE = PAGES };               // (the last: a password's symbols, a name's accents)
static const char *const PAGE[PAGES + 1][4] = {
    { "qwertyuiop", "asdfghjkl", "zxcvbnm" },
    { "QWERTYUIOP", "ASDFGHJKL", "ZXCVBNM" },
    { "1234567890", "@#$%&*-_+", "!?.,:/=" },
    { "1234567890", "()[]{}<>\\", ";'\"^~|`" },
    { "1234567890", "QWERTYUIOP", "ASDFGHJKL", "ZXCVBNM" },        // (a code's: the eraser after the last row)
};
static const char *const ACCENTS[3] = { "áéíóúüñç", "àèìòùâêô", "äöåøãõß" };      // (each two bytes, 0xC3 first)

enum { K_NONE = -1, K_PAGE = 40, K_SPACE, K_ERASE };
#if FIG_GLASS_CORNER                     // (as tall as the room over the button's target allows)
#define ROW_Y 138.0f                     // the first row's middle
#define ROW_H 66.0f                      // from a row's middle to the next one's
#define KEY_H 60.0f
static const float PITCH[3] = { 45, 49, 49 };
#else
#define ROW_Y 136.0f
#define ROW_H 62.0f
#define KEY_H 56.0f
static const float PITCH[3] = { 40, 43, 47 };
#endif
#define SIDE_W 84.0f                     // the page key and the eraser
#define SPACE_W 150.0f
#define FIELD_Y 58.0f
#define FIELD_H 44.0f

static struct {
    fig_keyboard_t k;
    char title[40];
    char text[FIG_KEYBOARD_MAX + 1];
    int n, page, pressed;
    const char *error;
    bool open;
} *K;

static void wipe(void)
{
    if (!K) return;
    volatile char *p = (volatile char *)K->text;          // (not left out as a store no one reads)
    for (size_t i = 0; i < sizeof K->text; i++) p[i] = 0;
    K->n = 0; K->open = false;
}

/// How many rows of characters, how far apart the keys of one are, and the middle of the whole row.
static int rows(void) { return K->page == CODE ? 4 : 3; }
static float pitch(int row) { return K->page == CODE ? PITCH[0] : PITCH[row]; }
static float middle(int row) { return row == 3 ? FIG_REF_C - (SIDE_W + FIG_SPACE_XXS) / 2 : FIG_REF_C; }
static bool accents(void) { return K->page == LAST_PAGE && !K->k.secret; }
static const char *row_of(int row) { return accents() ? ACCENTS[row] : PAGE[K->page][row]; }
static int row_n(int row) { return (int)strlen(row_of(row)) / (accents() ? 2 : 1); }
/// The character of key (row, i), its end after it: how many bytes.
static int char_of(int row, int i, char out[3])
{
    const char *c = row_of(row);
    if (!accents()) { out[0] = c[i]; out[1] = 0; return 1; }
    out[0] = c[2 * i]; out[1] = c[2 * i + 1]; out[2] = 0;
    if (!K->n && (uint8_t)out[1] >= 0xA0) out[1] = (char)(out[1] - 0x20);       // (a name starts with a capital: É of é; ß has none)
    return 2;
}

/// The keys: drawn through f, or (f NULL) the one at (x, y).
static int keys(const fig_xf_t *f, float a, float x, float y)
{
    const fig_theme_t *th = fig_theme();
    fig_text_style_t big = FIG_TYPE_TITLE_LARGE, small = FIG_TYPE_LABEL_MEDIUM;
    big.font = small.font = TF_MONO;                       // (l, I, 1 and O, 0 told apart)
    for (int row = 0; row < rows(); row++) {
        const int n = row_n(row);
        float cy = ROW_Y + row * ROW_H, p = pitch(row), x0 = middle(row) - n * p / 2;
        if (!f) {
            if (fabsf(y - cy) > ROW_H / 2) continue;
            int i = (int)floorf((x - x0) / p);
            if (i < 0 && x > x0 - 16) i = 0;               // (the ends reach a little past their keys)
            if (i >= n && x < x0 + n * p + (row == 3 ? 0 : 16)) i = n - 1;
            if (i >= 0 && i < n) return row * 10 + i;
            if (row < 3) return K_NONE;
            break;
        }
        for (int i = 0; i < n; i++) {
            float cx = x0 + (i + 0.5f) * p, w = p - FIG_SPACE_XXS;
            bool on = K->pressed == row * 10 + i;
            char s[3];
            char_of(row, i, s);
            fig_rrect(f, cx - w / 2, cy - KEY_H / 2, w, KEY_H, FIG_RADIUS_S, on ? th->primary : th->surfaceContainerHigh, a);
            fig_text_mid(&big, s, f, cx, cy, on ? th->onPrimary : th->onSurface, a);
        }
    }
    static const struct { int key; float cx, w; } LAST[3] = {
        { K_PAGE, FIG_REF_C - SPACE_W / 2 - FIG_SPACE_XXS - SIDE_W / 2, SIDE_W }, { K_SPACE, FIG_REF_C, SPACE_W },
        { K_ERASE, FIG_REF_C + SPACE_W / 2 + FIG_SPACE_XXS + SIDE_W / 2, SIDE_W } };
    float cy = ROW_Y + 3 * ROW_H;
    for (int i = K->page == CODE ? 2 : 0; i < 3; i++) {
        float cx = K->page == CODE ? middle(3) + row_n(3) * pitch(3) / 2 + FIG_SPACE_XXS + SIDE_W / 2 : LAST[i].cx, w = LAST[i].w;
        if (!f) {
            if (fabsf(y - cy) <= ROW_H / 2 && fabsf(x - cx) <= w / 2 + FIG_SPACE_XXS / 2) return LAST[i].key;
            continue;
        }
        bool on = K->pressed == LAST[i].key;
        fig_color_t bg = on ? th->primary : LAST[i].key == K_SPACE ? th->surfaceContainerHigh : th->primaryContainer;
        fig_color_t ink = on ? th->onPrimary : LAST[i].key == K_SPACE ? th->onSurfaceVariant : th->onPrimaryContainer;
        fig_rrect(f, cx - w / 2, cy - KEY_H / 2, w, KEY_H, FIG_RADIUS_S, bg, a);
        if (LAST[i].key == K_ERASE) fig_icon(f, FIG_ICON_BACKSPACE, cx, cy, FIG_ICON_SIZE_M, ink, a);
        else if (LAST[i].key == K_PAGE) fig_text_mid(&small, K->page == LOWER ? "AZ" : K->page == UPPER ? "09" : K->page == LAST_PAGE ? "az" : K->k.secret ? "#+" : "áñ", f, cx, cy, ink, a);   // (what it brings)
        else fig_rrect(f, cx - 28, cy + 6, 56, FIG_STROKE_MARK, FIG_STROKE_MARK / 2, ink, a);
    }
    return K_NONE;
}

static void draw(const fig_xf_t *f, float a)
{
    if (!K) return;
    const fig_theme_t *th = fig_theme();
    const fig_text_layer_t *t = fig_text_layer(&FIG_TYPE_LABEL_SMALL, K->title, 230, 1, FIG_TEXT_CENTER);
    if (t) fig_layer(t, f, FIG_REF_C - 115, 24, th->onSurfaceVariant, a);
    const float w = 310, x0 = FIG_REF_C - w / 2, cy = FIELD_Y + FIELD_H / 2;
    fig_rrect(f, x0, FIELD_Y, w, FIELD_H, FIG_RADIUS_FULL(FIELD_H), K->error ? th->errorContainer : th->surfaceContainer, a);
    if (K->error) fig_text_mid(&FIG_TYPE_LABEL_SMALL, K->error, f, FIG_REF_C, cy, th->onErrorContainer, a);
    else if (!K->n) fig_text_mid(&FIG_TYPE_LABEL_SMALL, K->k.hint, f, FIG_REF_C, cy, th->onSurfaceVariant, a);
    else if (K->k.secret) {                                // dots, and how many there are
        int dots = K->n > 15 ? 15 : K->n;
        for (int i = 0; i < dots; i++) fig_circle(f, FIG_REF_C + (i - (dots - 1) * 0.5f) * 14, cy, 4, th->onSurface, a);
        char c[8];
        snprintf(c, sizeof c, "%d", K->n);
        fig_text_mid(&FIG_TYPE_LABEL_SMALL, c, f, x0 + w - 28, cy, th->primary, a);
    } else {                                               // the end of the text, with the cursor after it
        const char *s = K->text;
        char two[FIG_KEYBOARD_MAX + 2];
        if (K->k.code && K->n > K->k.part) { snprintf(two, sizeof two, "%.*s %s", K->k.part, s, s + K->k.part); s = two; }      // (as the other screen has it)
        const fig_text_layer_t *l = fig_text_layer(&FIG_TYPE_LABEL_MEDIUM, s, 0, 1, FIG_TEXT_LEFT);
        while (l && l->box_w > w - 56 && s[0]) { do s++; while ((*s & 0xC0) == 0x80); l = fig_text_layer(&FIG_TYPE_LABEL_MEDIUM, s, 0, 1, FIG_TEXT_LEFT); }
        float lw = l ? l->box_w : 0;
        fig_text_mid(&FIG_TYPE_LABEL_MEDIUM, s, f, FIG_REF_C, cy, th->onSurface, a);
        fig_rrect(f, FIG_REF_C + lw / 2 + 3, cy - 14, FIG_STROKE_HAIRLINE, 28, 0, th->primary, a);
    }
    keys(f, a, 0, 0);
}

static void press(float x, float y, bool d) { if (K) K->pressed = d ? keys(NULL, 0, x, y) : K_NONE; }

static void tap(float x, float y)
{
    int k = K ? keys(NULL, 0, x, y) : K_NONE;
    if (k == K_NONE) return;
    K->error = NULL;
    if (k == K_PAGE) K->page = (K->page + 1) % PAGES;
    else if (k == K_ERASE) {
        while (K->n && (K->text[--K->n] & 0xC0) == 0x80) K->text[K->n] = 0;   // (a name from elsewhere can have an accent)
        K->text[K->n] = 0;
        if (!K->n && !K->k.secret && K->page == LOWER) K->page = UPPER;
    } else {
        char c[3] = " ";
        const int n = k == K_SPACE ? 1 : char_of(k / 10, k % 10, c);
        if (c[0] == ' ' && !K->k.secret && (!K->n || K->text[K->n - 1] == ' ')) return;
        if (K->n + n > K->k.max) K->error = TR("It's full");
        else {
            memcpy(K->text + K->n, c, (size_t)n + 1);
            K->n += n;
            if (accents() || (!K->k.secret && K->page == UPPER && K->n == 1)) K->page = LOWER;    // a name starts with a capital; an accent is one letter
        }
    }
    fig_sfx(FIG_SFX_CLICK);
}

#ifdef HOST
/// Where the key for the character at s is, for the simulator's `type`: its length (0: on another page, and (x, y) is the page key).
int fig__keyboard_where(const char *s, float *x, float *y)
{
    if (!K || !fig_keyboard_on()) return -1;
    *y = ROW_Y + 3 * ROW_H; *x = FIG_REF_C;
    if (*s == ' ' && K->page != CODE) return 1;
    for (int row = 0; row < rows(); row++)
        for (int i = 0; i < row_n(row); i++) {
            char c[3];
            const int n = char_of(row, i, c);
            if (!strncmp(s, c, (size_t)n)) { *x = middle(row) + (i + 0.5f - row_n(row) / 2.0f) * pitch(row); *y = ROW_Y + row * ROW_H; return n; }
        }
    *x = FIG_REF_C - SPACE_W / 2 - FIG_SPACE_XXS - SIDE_W / 2;
    return 0;
}
#endif
static const char *edge(int *icon, bool *tonal) { *icon = -1; *tonal = !K || K->n < K->k.min; return K ? K->k.action : NULL; }
static void edge_tap(void)
{
    if (!K) return;
    while (!K->k.secret && K->n && K->text[K->n - 1] == ' ') K->text[--K->n] = 0;
    if (K->n < K->k.min) { K->error = K->k.too_short; return; }
    const char *no = K->k.submit(K->text, K->k.ctx);
    if (no) { K->error = no; return; }
    if (K->k.secret) wipe();
    fig_nav_back();
}
static const fig_screen_t KEYBOARD = { .name = "keyboard", .draw = draw, .press = press, .tap = tap,
                                       .edge_action = edge, .edge_tap = edge_tap, .compact_edge = true };

bool fig_keyboard_on(void) { return fig_nav_on_stack(&KEYBOARD); }

void fig_keyboard_open(const fig_keyboard_t *k)
{
    if (!K) K = heap_caps_calloc(1, sizeof *K, MALLOC_CAP_SPIRAM);
    if (!K) return;
    wipe();
    K->k = *k;
    if (K->k.max <= 0 || K->k.max > FIG_KEYBOARD_MAX) K->k.max = FIG_KEYBOARD_MAX;
    snprintf(K->title, sizeof K->title, "%s", k->title ? k->title : "");
    if (k->text) snprintf(K->text, sizeof K->text, "%s", k->text);
    K->n = (int)strlen(K->text);
    K->page = k->code ? CODE : k->secret || K->n ? LOWER : UPPER;
    K->pressed = K_NONE; K->error = NULL; K->open = true;
    fig_nav_push(&KEYBOARD, FIG_ENTER_RISE);
}

void fig__keyboard_frame(bool locking)
{
    if (!K || !(locking ? K->k.secret : !fig_nav_on_stack(&KEYBOARD) && !fig_nav_moving())) return;   // (one leaving is still drawn)
    wipe();
    if (locking) return;                                   // (its screen goes with the lock; the next frame frees it)
    heap_caps_free(K);
    K = NULL;
}
