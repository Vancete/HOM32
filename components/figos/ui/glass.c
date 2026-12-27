// The rim of the glass (fig_widgets.h): what runs along the edge of the screen, on a round glass and on a square one.
#include "fig_os.h"
#include "widgets.h"

#include <math.h>

#define C FIG_REF_C

#if FIG_GLASS_CORNER
/// The corners of the glass drawn smaller, `half` its half width: as round as its own at full size, a disc when it's an
/// icon's size (what an app opens from).
float fig__glass_corner(float half)
{
    float t = (half / C - 0.25f) / 0.55f;
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    return half * (1 - (1 - FIG_GLASS_CORNER / C) * t);
}

float fig_glass_half(float y)
{
    const float d = fabsf(y - C) - (C - FIG_GLASS_CORNER);
    if (d <= 0) return C;
    if (d >= FIG_GLASS_CORNER) return 0;
    return C - FIG_GLASS_CORNER + sqrtf((float)FIG_GLASS_CORNER * FIG_GLASS_CORNER - d * d);
}

// The square glass, its corners rounded by FIG_GLASS_CORNER. A path along its edge, d px in from it, is four sides of
// 2 · SIDE and four quarter circles about the corners' centres, which every such path shares. An angle is a place on that
// path: 90° are always one quarter of it, so 12, 3, 6 and 9 o'clock stay the middles of the sides, and two paths at different
// depths have the same angle at the same place of a side.
#define SIDE (C - FIG_GLASS_CORNER)
#define TURN ((float)FIG_GLASS_CORNER * FIG_PI / 2)
#define QUARTER (2 * SIDE + TURN)
#define H (FIG_PI / 2)

/// Half the straight part of the path r from the middle. Near the glass its corners are concentric with the glass's; further
/// in those would come to a point, so they're rounder again.
static float side_at(float r)
{
    const float in = C - r - 24;
    return in <= 0 ? SIDE : fmaxf(0, r - (FIG_GLASS_CORNER - 24 + in * 0.4f));
}

void fig_rim_at(float ang, float r, float *x, float *y, float *dir)
{
    const float a = ang + H;                                        // from 12 o'clock
    const float q = roundf(a / H), s = (a - q * H) / H * QUARTER;   // the nearest side's middle, and px along from it
    const float d = fabsf(s), sg = s < 0 ? -1 : 1, side = side_at(r), rc = r - side;
    float u = d * side / SIDE, v = -r, t = 0;                                     // on the top side: u to the right, v down
    if (d > SIDE) {
        t = (d - SIDE) / TURN * H;                                  // (at most 45°: past it the next side is nearer)
        u = side + rc * sinf(t); v = -side - rc * cosf(t);
    }
    u *= sg; t *= sg;
    const int k = ((int)q % 4 + 4) % 4;
    const float cu[4] = { 1, 0, -1, 0 }, su[4] = { 0, 1, 0, -1 };
    *x = C + u * cu[k] - v * su[k];
    *y = C + u * su[k] + v * cu[k];
    if (dir) *dir = q * H + t;
}

float fig_rim_rad(float px, float r) { return px / QUARTER * H * SIDE / fmaxf(side_at(r), 1); }

float fig_rim_angle(float x, float y)
{
    const float dx = x - C, dy = y - C;
    float u, k;                                                     // the side it's nearest, and px along it from its middle
    if (fabsf(dy) >= fabsf(dx)) { k = dy < 0 ? 0 : 2; u = dy < 0 ? dx : -dx; }
    else { k = dx > 0 ? 1 : 3; u = dx > 0 ? dy : -dy; }
    const float v = fmaxf(fabsf(dx), fabsf(dy)), au = fabsf(u);
    float side = side_at(v), s;
    for (int i = 0; i < 3 && au > side && v > side; i++) side = side_at(side + hypotf(au - side, v - side));   // (in a corner: the path through it)
    if (au > side && v > side) s = SIDE + atan2f(au - side, v - side) / H * TURN;
    else s = side > 1 ? fminf(au / side, 1) * SIDE : 0;
    float a = k * H + (u < 0 ? -s : s) / QUARTER * H - H;
    return a > FIG_PI ? a - 2 * FIG_PI : a;
}
float fig_rim_depth(float x, float y)
{
    const float dx = fabsf(x - C), dy = fabsf(y - C);
    if (dx > SIDE && dy > SIDE) return FIG_GLASS_CORNER - hypotf(dx - SIDE, dy - SIDE);
    return C - fmaxf(dx, dy);
}

void fig_rim_arc(const fig_xf_t *f, float r, float w, float a0, float a1, fig_color_t c, float a)
{
    if (a <= 0.004f || !(w > 0)) return;
    if (a1 < a0) { const float t = a0; a0 = a1; a1 = t; }
    const bool ring = a1 - a0 >= 2 * FIG_PI;
    if (ring) a1 = a0 + 2 * FIG_PI;
    // its ends, the corners it passes in short steps, and the sides between them in one
    float xy[2 * 64];
    int n = 0;
    const float side = SIDE / QUARTER * H;                          // the angle a side's straight half takes
    #define ADD(ang) do { float x_, y_; fig_rim_at((ang), r, &x_, &y_, NULL); \
        if (n < 64) { xy[2 * n] = FIG_X(f, x_); xy[2 * n + 1] = FIG_Y(f, y_); n++; } } while (0)
    ADD(a0);
    for (int q = (int)floorf((a0 + H) / H) - 1; q * H - H < a1; q++) {
        const float s0 = q * H - H + side, s1 = (q + 1) * H - H - side;       // the corner after side q
        for (int i = 0; i <= 8; i++) { const float t = s0 + (s1 - s0) * i / 8; if (t > a0 + 1e-3f && t < a1 - 1e-3f) ADD(t); }
    }
    ADD(a1);
    #undef ADD
    if (n == 2 && (fabsf(xy[0] - xy[2]) < 0.01f || fabsf(xy[1] - xy[3]) < 0.01f)) {      // on one side: a bar
        const float k = w * f->k, x = fminf(xy[0], xy[2]) - k / 2, y = fminf(xy[1], xy[3]) - k / 2;
        fig_gfx_fill_rrect(x, y, fabsf(xy[0] - xy[2]) + k, fabsf(xy[1] - xy[3]) + k, k / 2, c, a);
    } else fig_gfx_polyline(xy, n, w * f->k, c, a);
}

void fig_rim_border(float w, fig_color_t c, float a)
{
    if (a <= 0.004f || !(w > 0)) return;
    const float o = 2, t = w + o, r = FIG_GLASS_CORNER + o - t / 2;             // (from 2 px past the glass: its edge is the panel's)
    fig_gfx_fill_rrect(C - SIDE, -o, 2 * SIDE, t, 0, c, a);
    fig_gfx_fill_rrect(C - SIDE, 2 * C - w, 2 * SIDE, t, 0, c, a);
    fig_gfx_fill_rrect(-o, C - SIDE, t, 2 * SIDE, 0, c, a);
    fig_gfx_fill_rrect(2 * C - w, C - SIDE, t, 2 * SIDE, 0, c, a);
    for (int q = 0; q < 4; q++)                                                  // the corners, from the lower right one
        fig_gfx_arc(C + (q == 0 || q == 3 ? SIDE : -SIDE), C + (q < 2 ? SIDE : -SIDE), r, t, q * H, (q + 1) * H, c, a);
}

void fig_glass_fill(const fig_xf_t *f, float over, fig_color_t c, float a)
{
    if (a <= 0.004f) return;
    const float s = (C + over) * f->k;
    // (a glass at rest fills the panel to its corners: the panel's own are rounder than any pixel's error)
    fig_gfx_fill_rrect(FIG_X(f, C) - s, FIG_Y(f, C) - s, 2 * s, 2 * s, fabsf(f->k - 1) < 1e-4f ? 0 : fig__glass_corner(C * f->k), c, a);
}
#else
float fig_glass_half(float y) { const float d = y - C, q = C * C - d * d; return q > 0 ? sqrtf(q) : 0; }
void fig_rim_at(float ang, float r, float *x, float *y, float *dir)
{
    *x = C + r * cosf(ang); *y = C + r * sinf(ang);
    if (dir) *dir = ang + FIG_PI / 2;
}
float fig_rim_rad(float px, float r) { return px / r; }
float fig_rim_angle(float x, float y) { return atan2f(y - C, x - C); }
float fig_rim_depth(float x, float y) { return C - hypotf(x - C, y - C); }
void fig_rim_arc(const fig_xf_t *f, float r, float w, float a0, float a1, fig_color_t c, float a)
{
    fig_gfx_arc(FIG_X(f, C), FIG_Y(f, C), r * f->k, w * f->k, a0, a1, c, a);
}
void fig_rim_border(float w, fig_color_t c, float a)
{
    if (a > 0.004f && w > 0) fig_gfx_arc(C, C, C + 1 - w / 2, w + 2, 0, 2 * FIG_PI, c, a);
}
void fig_glass_fill(const fig_xf_t *f, float over, fig_color_t c, float a)
{
    fig_gfx_fill_circle(FIG_X(f, C), FIG_Y(f, C), (C + over) * f->k, c, a);
}
#endif
