// See hub.h: headers, sub-headers, notes, cards and buttons, as the system's other pages have them.
#include "hub.h"

#include <stdio.h>
#include <string.h>

#include "esp_heap_caps.h"

#define NOTE_W 350.0f

static float card_h(const hub_row_t *r)
{
    const fig_text_layer_t *a = fig_text_layer(&FIG_TYPE_TITLE_SMALL, r->label, FIG_ROW_W - 2 * FIG_PAD_SCREEN, 2, FIG_TEXT_LEFT);
    const fig_text_layer_t *b = r->sub[0] ? fig_text_layer(&FIG_TYPE_BODY_MEDIUM, r->sub, FIG_ROW_W - 2 * FIG_PAD_SCREEN, 5, FIG_TEXT_LEFT) : NULL;
    const float ah = a ? a->box_h : 30, bh = b ? b->box_h + FIG_SPACE_XXS : 0;
    return 2 * FIG_PAD_SCREEN + ah + bh;
}

static void item(fig_list_t *L, int i, const fig_xf_t *f, float a, float w, float h, float rad, bool pressed)
{
    const hub_rows_t *R = L->ctx;
    const hub_row_t *r = &R->r[i];
    const fig_theme_t *th = fig_theme();
    if (i == 0) { fig_list_header(f, a, r->label, w / 2, 32); return; }
    switch (r->kind) {
    case HUB_SUB: fig_list_subheader(f, a, r->label, 28, 32); break;
    case HUB_NOTE:                       // (the width it was measured at: the row's can be narrower near the glass's edge)
        fig_layer(fig_text_layer(&FIG_TYPE_BODY_SMALL, r->sub, NOTE_W - 2 * FIG_SPACE_M, 6, FIG_TEXT_CENTER), f, (w - NOTE_W) / 2 + FIG_SPACE_M, FIG_SPACE_XS, th->onSurfaceVariant, a);
        break;
    case HUB_CARD: {
        fig_rrect(f, 0, 0, w, h, rad, th->surfaceContainer, a);
        const fig_text_layer_t *t = fig_text_layer(&FIG_TYPE_TITLE_SMALL, r->label, FIG_ROW_W - 2 * FIG_PAD_SCREEN, 2, FIG_TEXT_LEFT);
        const float th1 = t ? t->box_h : 30;                 // (measured before the next layer may take its place in the cache)
        fig_layer(t, f, FIG_PAD_SCREEN, FIG_PAD_SCREEN, r->b.sub_role == 2 ? th->error : th->onSurface, a);
        if (r->sub[0]) fig_layer(fig_text_layer(&FIG_TYPE_BODY_MEDIUM, r->sub, FIG_ROW_W - 2 * FIG_PAD_SCREEN, 5, FIG_TEXT_LEFT), f, FIG_PAD_SCREEN,
                                 FIG_PAD_SCREEN + th1 + FIG_SPACE_XXS, th->onSurfaceVariant, a);
        break;
    }
    case HUB_CUSTOM: if (r->draw) r->draw(f, a, w, h, r->tag); break;
    default: fig_button_draw(f, a, &r->b, 0, 0, w, h, rad, 1, pressed);
    }
}

hub_rows_t *hub_rows_new(int max)
{
    if (max > FIG_LIST_MAX) max = FIG_LIST_MAX;
    hub_rows_t *R = heap_caps_calloc(1, sizeof *R + max * sizeof(hub_row_t), MALLOC_CAP_SPIRAM);
    if (R) R->max = max;
    return R;
}
bool hub_rows_grow(hub_rows_t **R, int max)
{
    hub_rows_t *const was = *R, *N = was && was->max >= (max < FIG_LIST_MAX ? max : FIG_LIST_MAX) ? was : hub_rows_new(max);
    if (!N) return was;                                    // (no memory for a longer one: the one there is, as full as it gets)
    if (N == was) return true;
    if (was) {
        N->L = was->L; N->n = was->n;
        N->L.sl.ctx = &N->L; N->L.ctx = N;                 // (the list points into itself: not at the one freed now)
        heap_caps_free(was);
    }
    *R = N;
    return true;
}
void hub_rows_begin(hub_rows_t *R, const char *head)
{
    R->n = 0; R->footer = false;
    fig_list_footer_off(&R->L);
    hub_row(R, HUB_SUB, -1, -1, head, NULL);
}
int hub_row(hub_rows_t *R, int kind, int tag, int icon, const char *label, const char *sub)
{
    const int i = R->n < R->max ? R->n++ : R->max - 1;
    hub_row_t *r = &R->r[i];
    r->kind = (uint8_t)kind; r->tag = (int16_t)tag; r->h = 0; r->draw = NULL;
    snprintf(r->label, sizeof r->label, "%s", label ? label : "");
    snprintf(r->sub, sizeof r->sub, "%s", sub ? sub : "");
    r->b = (fig_button_t){ .icon = icon, .label = r->label, .sub = r->sub[0] ? r->sub : NULL, .kind = FIG_BTN_CONTAINER };
    return i;
}
void hub_rows_end(hub_rows_t *R, bool keep)
{
    fig_list_t *L = &R->L;
    const int was = L->n;
    bool same = keep && was == R->n;
    L->n = R->n; L->draw = item; L->ctx = R;
    for (int i = 0; i < R->n; i++) {
        hub_row_t *r = &R->r[i];
        int h;
        if (i == 0) { h = FIG_LIST_HEADER_H; L->w[i] = FIG_LIST_HEADER_W; L->r0[i] = 0; }
        else {
            const fig_text_layer_t *t = r->kind == HUB_NOTE ? fig_text_layer(&FIG_TYPE_BODY_SMALL, r->sub, NOTE_W - 2 * FIG_SPACE_M, 6, FIG_TEXT_CENTER) : NULL;
            h = r->kind == HUB_SUB ? 80 : r->kind == HUB_NOTE ? (int)((t ? t->box_h : 60) + FIG_SPACE_L) : r->kind == HUB_CARD ? (int)card_h(r)
              : r->kind == HUB_CUSTOM ? r->h : (int)fig_button_height(&r->b, FIG_ROW_W);
            L->w[i] = r->kind == HUB_NOTE ? NOTE_W : FIG_ROW_W;
            L->r0[i] = r->kind == HUB_BUTTON ? FIG_RADIUS_L : r->kind == HUB_CARD ? FIG_RADIUS_M : 0;
        }
        same &= L->h[i] == h;
        L->h[i] = (int16_t)h;
    }
    if (same) return;
    // rows came, went or grew: laid out again, with the row that was in the middle still there
    const int anchor = L->sl.anchor;
    const float edge = L->sl.anchor_edge;
    const bool up = L->sl.anchor_up, top = was && fig_list_first_offset(L) < 8;       // (not scrolled: it stays at its start)
    fig_list_reset(L, FIG_LIST_PAD_TOP, FIG_LIST_PAD_BOTTOM, false);
    if (keep && was && !top && anchor < L->n) { L->sl.anchor = anchor; L->sl.anchor_edge = edge; L->sl.anchor_up = up; }
}
int hub_rows_hit(hub_rows_t *R, float x, float y)
{
    if (!R) return -1;
    const int i = fig_list_hit(&R->L, x, y);
    if (i == FIG_LIST_FOOTER) return HUB_FOOTER;
    return i > 0 && i < R->n && R->r[i].kind == HUB_BUTTON ? R->r[i].tag : -1;
}
void hub_rows_sweep(hub_rows_t **R, const fig_screen_t *s)
{
    if (!*R || fig_nav_has(s) || fig_nav_moving()) return;   // (one leaving is still drawn)
    heap_caps_free(*R);
    *R = NULL;
}
