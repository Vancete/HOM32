// Files: what's on the memory card (fig_files.h). figOS's reference app for that service.
//   folder    a folder's folders and files, folders first; a tap goes in (a page a folder, up to DEEP of them); the top one
//             ends with the card's free space. No card, one figOS can't read, an empty folder: each says so
//   file      its name, kind and size, Delete (asked twice), and Open at the bottom
//   text      the text view, read only: the first 16 KB of a file that is text
#include "files_app.h"

#include <stdio.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"

#define DEEP 6                               // folders inside folders
#define SHOWN 44                             // a folder's rows, up to a list's 48

typedef struct {
    fig_list_t L;
    char path[FIG_FILES_PATH_MAX];
    fig_file_t f[SHOWN];
    int n, req;                              // req: the request in flight
    double asked;                            // fig_now() of it
    bool more, stale;                        // more than there's room for; something in it was deleted
    fig_err_t error;
} level_t;
static level_t *level[DEEP];
static const fig_screen_t FOLDER[DEEP];
static const fig_screen_t FILE_PAGE;
static fig_screen_t TEXT;                    // (not const: .swipe follows the text view)

static int here(void) { return (int)(intptr_t)fig_nav_current()->ctx; }

static void size_words(char *o, size_t n, uint64_t b)
{
    if (b < 1000) snprintf(o, n, "%u bytes", (unsigned)b);
    else if (b < 1000000) snprintf(o, n, "%u KB", (unsigned)((b + 500) / 1000));
    else if (b < 1000000000) snprintf(o, n, "%.1f MB", (float)(b / 1000) / 1000);
    else snprintf(o, n, "%.1f GB", (float)(b / 1000000) / 1000);
}
static const char *last_part(const char *p) { const char *s = strrchr(p, '/'); return s ? s + 1 : p; }
static const char *extension(const char *p) { const char *d = strrchr(last_part(p), '.'); return d ? d + 1 : ""; }
static bool one_of(const char *e, const char *set)              // set: "txt md …"
{
    char low[8];
    size_t n = strlen(e);
    if (!n || n >= sizeof low) return false;
    for (size_t i = 0; i <= n; i++) low[i] = e[i] >= 'A' && e[i] <= 'Z' ? (char)(e[i] + 32) : e[i];
    for (const char *s = set; (s = strstr(s, low)); s += n)
        if ((s == set || s[-1] == ' ') && (!s[n] || s[n] == ' ')) return true;
    return false;
}
static const char *kind_of(const char *name)
{
    const char *e = extension(name);
    if (one_of(e, "txt md log csv json xml ini yaml yml cfg conf c h py js html css")) return "Text";
    if (one_of(e, "jpg jpeg png gif bmp webp svg heic")) return "Picture";
    if (one_of(e, "mp3 wav ogg flac m4a aac opus")) return "Sound";
    if (one_of(e, "mp4 mov avi mkv webm")) return "Video";
    return "File";
}

// ===== a folder =====

static void ask(int k);
static const char *title_of(const level_t *v) { return v->path[0] ? last_part(v->path) : "Memory card"; }
static void item(fig_list_t *L, int i, const fig_xf_t *f, float a, float w, float h, float r, bool pressed)
{
    const level_t *v = L->ctx;
    if (i == 0) {
        fig_layer(fig_text_layer(&FIG_TYPE_TITLE_MEDIUM, title_of(v), w, 2, FIG_TEXT_CENTER), f, 0, 24, fig_theme()->onBackground, a);
        return;
    }
    if (i > v->n) {                                                    // what there is to say after the rows, or in place of them
        fig_card_t c;
        fig_card(&c);
        char t[112] = "", left[16], all[16];
        if (v->req) snprintf(t, sizeof t, "Looking at the card");
        else if (v->error == FIG_ERR_OFFLINE)
            snprintf(t, sizeof t, "%s", c.state == FIG_CARD_UNREADABLE ? "figOS can\xE2\x80\x99t read this card. It reads FAT16 and FAT32." : "No memory card. Put a microSD card in the slot.");
        else if (v->error) snprintf(t, sizeof t, "The card didn\xE2\x80\x99t answer. Take it out and put it back.");
        else if (v->more) snprintf(t, sizeof t, "Only the first %d are shown.", v->n);
        else if (!v->n) snprintf(t, sizeof t, "Nothing in this folder.");
        else if (c.total) { size_words(left, sizeof left, c.free); size_words(all, sizeof all, c.total); snprintf(t, sizeof t, "%s free of %s", left, all); }
        fig_layer(fig_text_layer(&FIG_TYPE_BODY_MEDIUM, t, w - 16, 3, FIG_TEXT_CENTER), f, 8, 8, fig_theme()->onSurfaceVariant, a);
        return;
    }
    const fig_file_t *e = &v->f[i - 1];
    char sub[24];
    size_words(sub, sizeof sub, e->size);
    const fig_button_t b = { .icon = e->folder ? FIG_ICON_FOLDER : FIG_ICON_DESCRIPTION, .label = e->name, .sub = e->folder ? NULL : sub, .kind = FIG_BTN_CONTAINER };
    fig_button_draw(f, a, &b, 0, 0, w, h, r, 1, pressed);
}
static void build(int k, bool keep)
{
    level_t *v = level[k];
    if (!v) return;
    const int was = v->L.n;
    int n = 0;
    v->L.ctx = v; v->L.draw = item;
    v->L.h[n] = (int16_t)(24 + fig_text_layer(&FIG_TYPE_TITLE_MEDIUM, title_of(v), FIG_LIST_HEADER_W, 2, FIG_TEXT_CENTER)->h + 24); v->L.w[n] = FIG_LIST_HEADER_W; v->L.r0[n++] = 0;
    for (int i = 0; i < v->n; i++) {
        const fig_button_t b = { .icon = FIG_ICON_FOLDER, .label = v->f[i].name, .sub = v->f[i].folder ? NULL : "0" };
        v->L.h[n] = (int16_t)fig_button_height(&b, FIG_ROW_W); v->L.w[n] = FIG_ROW_W; v->L.r0[n++] = FIG_RADIUS_L;
    }
    if (!v->n || v->more || (!k && !v->error)) { v->L.h[n] = v->n ? 64 : 130; v->L.w[n] = 350; v->L.r0[n++] = 0; }
    v->L.n = n;
    if (v->error && !v->req) fig_list_footer(&v->L, -1, "Look again", false); else fig_list_footer_off(&v->L);
    if (!keep || was != n) fig_list_reset(&v->L, FIG_LIST_PAD_TOP, FIG_LIST_PAD_BOTTOM, false);
}
static void counted(const fig_files_result_t *r, void *ctx) { (void)r; (void)ctx; }     // (the last row reads fig_card)
static void listed(const fig_files_result_t *r, void *ctx)
{
    const int k = (int)(intptr_t)ctx;
    level_t *v = level[k];
    if (!v || v->req != r->id) return;
    v->req = 0; v->error = r->error; v->n = 0; v->more = r->more;
    for (int i = 0; i < r->n; i++) {
        if (r->files[i].name[0] == '.' || !strcmp(r->files[i].name, "System Volume Information")) continue;   // (computers' own)
        if (v->n == SHOWN) { v->more = true; break; }
        v->f[v->n++] = r->files[i];
    }
    build(k, false);
    fig_card_t c;
    fig_card(&c);
    if (!k && !r->error && !c.total) fig_card_look(counted, NULL);
}
static void ask(int k)
{
    level_t *v = level[k];
    if (!v || v->req) return;
    const int id = fig_files_list(v->path, listed, (void *)(intptr_t)k);
    v->error = id < 0 ? (fig_err_t)id : FIG_OK;
    v->req = id > 0 ? id : 0;
    v->asked = fig_now(); v->stale = false;
    build(k, true);
}
static void folder_enter(void) { build(here(), false); }
static void folder_step(float dt)
{
    level_t *v = level[here()];
    if (!v) return;
    if (v->stale && !v->req) ask(here());
    fig_list_step(&v->L, dt);
}
static void folder_draw(const fig_xf_t *f, float a) { level_t *v = level[here()]; if (v) fig_list_draw(&v->L, f, a); }
/// The wait, once it's long enough to need saying.
static bool waits(void) { const level_t *v = level[here()]; return v && v->req && !v->n && fig_now() - v->asked > 0.5; }
static void folder_moving(const fig_xf_t *f, float a) { if (waits()) fig_loading(f, a, FIG_REF_C, 330, FIG_LOADING_M, false); }
static bool folder_box(int b[4]) { return waits() && fig_loading_box(FIG_REF_C, 330, FIG_LOADING_M, b); }
static void folder_press(float x, float y, bool d) { level_t *v = level[here()]; if (v) fig_list_press(&v->L, x, y, d); }
static bool folder_drag(int p, int axis, float dx, float dy, float s) { level_t *v = level[here()]; return v && fig_list_drag(&v->L, p, axis, dy); }

static struct { char path[FIG_FILES_PATH_MAX]; uint32_t size; int from; fig_list_t *L; int req; } file;       // the file page's
static bool open_level(int k, const char *path)
{
    if (!level[k] && !(level[k] = heap_caps_calloc(1, sizeof *level[k], MALLOC_CAP_SPIRAM))) return false;
    level_t *v = level[k];
    if (v->req) fig_files_cancel(v->req);
    v->req = 0; v->n = 0; v->more = false;
    snprintf(v->path, sizeof v->path, "%s", path);
    ask(k);
    return true;
}
static void folder_tap(float x, float y)
{
    const int k = here();
    level_t *v = level[k];
    const int i = v ? fig_list_hit(&v->L, x, y) : -1;
    if (i == FIG_LIST_FOOTER) { fig_sfx(FIG_SFX_CLICK); ask(k); return; }
    if (i < 1 || i > v->n) return;
    const fig_file_t *e = &v->f[i - 1];
    char p[FIG_FILES_PATH_MAX];
    const int len = snprintf(p, sizeof p, "%s%s%s", v->path, v->path[0] ? "/" : "", e->name);
    if (len >= (int)sizeof p || (e->folder && k + 1 == DEEP)) { fig_confirm_show(false, "Too deep to open", &FILES_APP); return; }
    fig_sfx(FIG_SFX_CLICK);
    if (e->folder) { if (open_level(k + 1, p)) fig_nav_push(&FOLDER[k + 1], FIG_ENTER_PUSH); return; }
    snprintf(file.path, sizeof file.path, "%s", p);
    file.size = e->size; file.from = k;
    fig_nav_push(&FILE_PAGE, FIG_ENTER_PUSH);
}
#define LEVEL(k) { .name = "files", .app = &FILES_APP, .enter = folder_enter, .step = folder_step, .draw = folder_draw, .draw_moving = folder_moving, \
                   .moving_box = folder_box, .press = folder_press, .tap = folder_tap, .drag = folder_drag, .ctx = (void *)(intptr_t)(k) }
static const fig_screen_t FOLDER[DEEP] = { LEVEL(0), LEVEL(1), LEVEL(2), LEVEL(3), LEVEL(4), LEVEL(5) };

// ===== a file =====

static fig_textview_t *tv;
static const fig_text_layer_t *name_layer(void) { return fig_text_layer(&FIG_TYPE_TITLE_MEDIUM, last_part(file.path), FIG_LIST_HEADER_W, 3, FIG_TEXT_CENTER); }
static bool in_part(void) { return file.size > FIG_FILES_READ_MAX; }
static void file_item(fig_list_t *L, int i, const fig_xf_t *f, float a, float w, float h, float r, bool pressed)
{
    (void)L;
    const fig_theme_t *th = fig_theme();
    if (i == 0) {
        char t[40], s[16];
        size_words(s, sizeof s, file.size);
        snprintf(t, sizeof t, "%s, %s", kind_of(file.path), s);
        const float y = 20 + name_layer()->h + 12;
        fig_layer(name_layer(), f, 0, 20, th->onBackground, a);
        fig_text_c(&FIG_TYPE_BODY_MEDIUM, t, f, w / 2, y, th->onSurfaceVariant, a);
        if (in_part()) fig_text_c(&FIG_TYPE_BODY_SMALL, "Opens the first 16 KB", f, w / 2, y + 36, th->onSurfaceVariant, a);
        return;
    }
    const fig_button_t b = { .icon = FIG_ICON_CLOSE, .label = "Delete", .kind = FIG_BTN_CONTAINER };
    fig_button_draw(f, a, &b, 0, 0, w, h, r, 1, pressed);
}
static void file_enter(void)
{
    if (!file.L && !(file.L = fig_list_alloc())) return;
    fig_list_t *L = file.L;
    const fig_button_t b = { .icon = FIG_ICON_CLOSE, .label = "Delete" };
    L->n = 2; L->draw = file_item;
    L->h[0] = (int16_t)(20 + name_layer()->h + 12 + (in_part() ? 92 : 60));
    L->w[0] = FIG_LIST_HEADER_W; L->r0[0] = 0;
    L->h[1] = (int16_t)fig_button_height(&b, FIG_ROW_W); L->w[1] = FIG_ROW_W; L->r0[1] = FIG_RADIUS_L;
    fig_list_footer(L, -1, "Open", false);
    fig_list_reset(L, FIG_LIST_PAD_TOP, FIG_LIST_PAD_BOTTOM, false);
}
static void deleted(const fig_files_result_t *r, void *ctx)
{
    const int k = (int)(intptr_t)ctx;
    fig_confirm_show(!r->error, r->error ? "Couldn\xE2\x80\x99t delete it" : "Deleted", &FILES_APP);
    if (level[k]) level[k]->stale = true;
    if (!r->error && fig_nav_top() == &FILE_PAGE) fig_nav_back();
}
static void do_delete(void *ctx)
{
    (void)ctx;
    if (fig_files_remove(file.path, deleted, (void *)(intptr_t)file.from) < 0) fig_confirm_show(false, "The card is busy", &FILES_APP);
}
/// It reads as text: no zeros, and UTF-8 throughout (a character cut at the end is left out: *n).
static bool is_text(const uint8_t *s, uint32_t *n)
{
    uint32_t i = 0;
    while (i < *n) {
        const uint8_t c = s[i];
        const int more = c < 0x80 ? 0 : (c & 0xE0) == 0xC0 ? 1 : (c & 0xF0) == 0xE0 ? 2 : (c & 0xF8) == 0xF0 ? 3 : -1;
        if (!c || more < 0) return false;
        if (i + more >= *n) break;
        for (int k = 1; k <= more; k++) if ((s[i + k] & 0xC0) != 0x80) return false;
        i += 1 + more;
    }
    *n = i;
    return true;
}
static void opened(const fig_files_result_t *r, void *ctx)
{
    (void)ctx;
    file.req = 0;
    if (fig_nav_top() != &FILE_PAGE) return;
    uint32_t n = r->len;
    if (r->error) { fig_confirm_show(false, "Couldn\xE2\x80\x99t read it", &FILES_APP); return; }
    if (!is_text(r->data, &n)) { fig_confirm_show(false, "It isn\xE2\x80\x99t text", &FILES_APP); return; }
    if (!tv && !(tv = fig_textview_alloc(&FILES_APP))) { fig_confirm_show(false, "Not enough memory", &FILES_APP); return; }
    tv->editable = false; tv->title_first_line = false;
    fig_textview_set(tv, (const char *)r->data, (int)n);
    fig_nav_push(&TEXT, FIG_ENTER_PUSH);
}
static void ask_delete(void)
{
    char t[96];
    snprintf(t, sizeof t, "%.60s will be gone from the card.", last_part(file.path));
    fig_alert_open(&(fig_alert_t){ .app = &FILES_APP, .icon = FIG_ICON_CLOSE, .title = "Delete this file?", .text = t, .on_confirm = do_delete });
}
static void file_step(float dt) { if (file.L) fig_list_step(file.L, dt); }
static void file_draw(const fig_xf_t *f, float a) { if (file.L) fig_list_draw(file.L, f, a); }
static void file_press(float x, float y, bool d) { if (file.L) fig_list_press(file.L, x, y, d); }
static bool file_drag(int p, int axis, float dx, float dy, float v) { return file.L && fig_list_drag(file.L, p, axis, dy); }
static void file_tap(float x, float y)
{
    const int i = file.L ? fig_list_hit(file.L, x, y) : -1;
    if (i == 1) { fig_sfx(FIG_SFX_CLICK); ask_delete(); }
    if (i != FIG_LIST_FOOTER || file.req) return;
    fig_sfx(FIG_SFX_CLICK);
    const int id = fig_files_read(file.path, 0, FIG_FILES_READ_MAX, opened, NULL);
    if (id < 0) fig_confirm_show(false, "The card is busy", &FILES_APP); else file.req = id;
}
static const fig_screen_t FILE_PAGE = { .name = "files file", .app = &FILES_APP, .enter = file_enter, .step = file_step, .draw = file_draw,
                                        .press = file_press, .tap = file_tap, .drag = file_drag };

// ===== its text =====

static void text_raw(bool on, float x, float y, double t) { if (tv) fig_textview_touch(tv, on, x, y, t); }
static void text_step(float dt) { if (tv) { fig_textview_step(tv, dt); TEXT.swipe = fig_textview_swipe(tv); } }
static void text_draw(const fig_xf_t *f, float a) { if (tv) fig_textview_draw(tv, f, a); }
static fig_screen_t TEXT = { .name = "files text", .app = &FILES_APP, .step = text_step, .draw = text_draw, .raw = text_raw };

// ===== the app =====

static void on_frame(float dt)
{
    (void)dt;
    // what a page held goes when it has left the stack
    for (int k = 0; k < DEEP; k++)
        if (level[k] && !fig_nav_on_stack(&FOLDER[k])) { if (level[k]->req) fig_files_cancel(level[k]->req); heap_caps_free(level[k]); level[k] = NULL; }
    if (file.L && !fig_nav_on_stack(&FILE_PAGE)) { if (file.req) fig_files_cancel(file.req); file.req = 0; heap_caps_free(file.L); file.L = NULL; }
    if (tv && !fig_nav_on_stack(&TEXT)) { fig_textview_free(tv); tv = NULL; }
}
static void on_open(void)
{
    if (fig_nav_has(&FOLDER[0])) fig_nav_jump(NULL);
    if (!open_level(0, "")) { fig_confirm_show(false, "Not enough memory", &FILES_APP); return; }
    fig_nav_push(&FOLDER[0], FIG_ENTER_PUSH);
}

extern const fig_app_icon_t FILES_ICON;        // files_icon.c (tools/gen-app-icons.py, design/round-shell/icons/files.svg)
const fig_app_t FILES_APP = { .icon_image = &FILES_ICON,
    .id = "files", .name = "Files", .icon = FIG_ICON_SD_CARD, .seed = 0x9BC2E5, .needs = FIG_HW_CARD,
    .on_frame = on_frame, .on_open = on_open, .quick_settings = true,
};
