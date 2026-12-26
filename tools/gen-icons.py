#!/usr/bin/env python3
"""figOS's own icons, drawn here from simple shapes on Material Symbols' 24-unit grid and added to
components/figos/include/fig_icons.h after the Material ones (which this script never touches).

  tools/gen-icons.py             write them into fig_icons.h
  tools/gen-icons.py --check     fail when the header isn't what this script writes
  tools/gen-icons.py --sheet OUT.png   the icons, large, to look at (needs Pillow)

A shape is a closed outline in 1/64 units, filled by the non-zero rule: `add` shapes go one way round, `cut` ones the
other, so a cut is a hole in what is under it.
"""
import math, os, re, sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
HEADER = os.path.join(ROOT, 'components/figos/include/fig_icons.h')
STEP = 12                                   # degrees between an arc's points


def poly(points, r=0.0):
    """A polygon whose corners are rounded: points (x, y) or (x, y, its own radius)."""
    out, n = [], len(points)
    for i in range(n):
        p, a, b = points[i], points[i - 1], points[(i + 1) % n]
        rad = p[2] if len(p) > 2 else r
        ax, ay, bx, by = a[0] - p[0], a[1] - p[1], b[0] - p[0], b[1] - p[1]
        la, lb = math.hypot(ax, ay), math.hypot(bx, by)
        ax, ay, bx, by = ax / la, ay / la, bx / lb, by / lb
        half = math.acos(max(-1, min(1, ax * bx + ay * by))) / 2
        d = min(rad / math.tan(half), la / 2, lb / 2) if rad > 0 else 0
        if d <= 0:
            out.append((p[0], p[1])); continue
        rr = d * math.tan(half)
        mx, my = ax + bx, ay + by
        lm = math.hypot(mx, my)
        cx, cy = p[0] + mx / lm * rr / math.sin(half), p[1] + my / lm * rr / math.sin(half)
        a0 = math.atan2(p[1] + ay * d - cy, p[0] + ax * d - cx)
        a1 = math.atan2(p[1] + by * d - cy, p[0] + bx * d - cx)
        sw = (a1 - a0 + math.pi) % (2 * math.pi) - math.pi
        k = max(1, round(abs(math.degrees(sw)) / STEP))
        out += [(cx + rr * math.cos(a0 + sw * j / k), cy + rr * math.sin(a0 + sw * j / k)) for j in range(k + 1)]
    return out


def rect(x, y, w, h, r=0.0): return poly([(x, y), (x + w, y), (x + w, y + h), (x, y + h)], r)
def circle(cx, cy, r): return [(cx + r * math.cos(math.radians(a)), cy + r * math.sin(math.radians(a))) for a in range(0, 360, STEP)]


def oval(cx, cy, rx, ry): return [(cx + rx * math.cos(math.radians(a)), cy + ry * math.sin(math.radians(a))) for a in range(0, 360, STEP)]


def bar(x0, y0, x1, y1, w):
    """A line with round ends."""
    a = math.atan2(y1 - y0, x1 - x0)
    out = []
    for cx, cy, s in ((x1, y1, a - math.pi / 2), (x0, y0, a + math.pi / 2)):
        out += [(cx + w / 2 * math.cos(s + math.pi * j / 12), cy + w / 2 * math.sin(s + math.pi * j / 12)) for j in range(13)]
    return out


def arc(cx, cy, r, w, a0, a1):
    """A stroked arc with round ends, degrees clockwise from 3 o'clock."""
    p = lambda rr, a: (cx + rr * math.cos(math.radians(a)), cy + rr * math.sin(math.radians(a)))
    n = max(2, round(abs(a1 - a0) / STEP))
    out = [p(r + w / 2, a0 + (a1 - a0) * i / n) for i in range(n + 1)]
    e = p(r, a1)
    out += [(e[0] + w / 2 * math.cos(math.radians(a1 + t)), e[1] + w / 2 * math.sin(math.radians(a1 + t))) for t in range(15, 180, 15)]
    out += [p(r - w / 2, a1 + (a0 - a1) * i / n) for i in range(n + 1)]
    s = p(r, a0)
    out += [(s[0] + w / 2 * math.cos(math.radians(a0 + 180 + t)), s[1] + w / 2 * math.sin(math.radians(a0 + 180 + t))) for t in range(15, 180, 15)]
    return out


def drop(cx, tip, cy, r):
    """A drop: a tip over a circle, their tangents its sides."""
    d = cy - tip
    t = math.degrees(math.acos(r / d))
    return [(cx, tip)] + [(cx + r * math.cos(math.radians(a)), cy + r * math.sin(math.radians(a)))
                          for a in [-90 + t + (360 - 2 * t) * i / 28 for i in range(29)]]


# name → [(shape, cut?)]
ICONS = {
    'HOME': [(poly([(12, 3), (20, 9.4), (20, 20.5), (4, 20.5), (4, 9.4)], 1.3), 0), (rect(9.6, 13.4, 4.8, 8, 0.6), 1)],
    'FOLDER': [(poly([(2.5, 5), (9.2, 5), (11.3, 7), (21.5, 7), (21.5, 19.5), (2.5, 19.5)], 1.3), 0)],
    'DESCRIPTION': [(poly([(5, 2.5), (14, 2.5, .6), (19, 7.5, .6), (19, 21.5), (5, 21.5)], 1.5), 0),
                    (bar(8.6, 12.2, 15.4, 12.2, 1.6), 1), (bar(8.6, 16, 15.4, 16, 1.6), 1)],
    'SD_CARD': [(poly([(10, 2.5, .8), (18.5, 2.5), (18.5, 21.5), (5.5, 21.5), (5.5, 7, .8)], 1.5), 0),
                (bar(10.4, 6.4, 10.4, 8.8, 1.5), 1), (bar(13, 6.4, 13, 8.8, 1.5), 1), (bar(15.6, 6.4, 15.6, 8.8, 1.5), 1)],
    'OUTLET': [(rect(3, 3, 18, 18, 4), 0), (circle(12, 12, 6.2), 1), (circle(9.6, 12, 1.25), 0), (circle(14.4, 12, 1.25), 0)],
    'THERMOSTAT': [(rect(8.6, 2.4, 6.8, 15, 3.4), 0), (circle(12, 17, 4.9), 0), (rect(10.6, 4.4, 2.8, 5, 1.4), 1)],
    'DOOR': [(rect(5.5, 2.5, 13, 18, 1.4), 0), (bar(3.6, 20.6, 20.4, 20.6, 1.8), 0), (circle(15.1, 12, 1.25), 1)],
    'BLINDS': [(bar(3.6, 4, 20.4, 4, 2), 0), (bar(5.2, 8, 18.8, 8, 2), 0), (bar(5.2, 12, 18.8, 12, 2), 0), (bar(5.2, 16, 18.8, 16, 2), 0),
               (circle(12, 20, 1.5), 0)],
    'MOTION': [(circle(12, 12, 2.6), 0), (arc(12, 12, 6, 2, -50, 50), 0), (arc(12, 12, 6, 2, 130, 230), 0),
               (arc(12, 12, 9.6, 2, -45, 45), 0), (arc(12, 12, 9.6, 2, 135, 225), 0)],
    'WATER_DROP': [(drop(12, 2.4, 14.4, 7.2), 0)],
    'HUB': [(circle(12, 12, 3.4), 0)] + [(circle(12 + 8 * math.cos(math.radians(a)), 12 + 8 * math.sin(math.radians(a)), 2.4), 0) for a in (-90, -18, 54, 126, 198)]
           + [(bar(12, 12, 12 + 7 * math.cos(math.radians(a)), 12 + 7 * math.sin(math.radians(a)), 1.4), 0) for a in (-90, -18, 54, 126, 198)],
    'BAR_CHART': [(rect(4, 12, 3.6, 8.5, 1), 0), (rect(10.2, 3.5, 3.6, 17, 1), 0), (rect(16.4, 8, 3.6, 12.5, 1), 0)],
    'LANGUAGE': [(circle(12, 12, 9.5), 0), (circle(12, 12, 7.7), 1)]      # a globe: its edge, three meridians, two parallels
                + [(oval(12, 12, 4.7, 9.4), 0), (oval(12, 12, 2.9, 7.7), 1), (rect(11.1, 3.4, 1.8, 17.2), 0),
                   (rect(3.6, 8.1, 16.8, 1.8), 0), (rect(3.6, 14.1, 16.8, 1.8), 0)],
}


def turned(p, cut):
    """The outline in 1/64 units, clockwise on the screen (or the other way for a cut)."""
    q = []
    for x, y in p:
        v = (round(x * 64), round(y * 64))
        if not q or q[-1] != v: q.append(v)
    if q[0] == q[-1]: q.pop()
    area = sum(q[i - 1][0] * q[i][1] - q[i][0] * q[i - 1][1] for i in range(len(q)))
    return q[::-1] if (area > 0) == bool(cut) else q


def made():
    s = open(HEADER, encoding='utf-8').read()
    for n in ICONS:                                                  # what an earlier run added
        s = re.sub(rf', FIG_ICON_{n}\b(?=[,\s])', '', s)
        s = re.sub(rf'^static const \w+ FIG_ICON_{n}_[PS]\[\].*\n', '', s, flags=re.M)
        s = re.sub(rf'^    \{{ FIG_ICON_{n}_P, .*\n', '', s, flags=re.M)
    s = re.sub(r'^// drawn by tools/gen-icons.py.*\n', '', s, flags=re.M)
    data, rows = ['// drawn by tools/gen-icons.py: do not edit'], []
    for n, shapes in ICONS.items():
        pts, starts = [], [0]
        for p, cut in shapes:
            pts += turned(p, cut); starts.append(len(pts))
        data.append(f'static const int16_t FIG_ICON_{n}_P[] = {{ {", ".join(f"{x}, {y}" for x, y in pts)} }};')
        data.append(f'static const uint16_t FIG_ICON_{n}_S[] = {{ {", ".join(map(str, starts))} }};')
        rows.append(f'    {{ FIG_ICON_{n}_P, FIG_ICON_{n}_S, (int)(sizeof FIG_ICON_{n}_S / sizeof FIG_ICON_{n}_S[0]) - 1 }},')
    m = re.search(r', FIG_ICON_COUNT', s)
    s = s[:m.start()] + ''.join(f', FIG_ICON_{n}' for n in ICONS) + s[m.start():]
    t = re.search(r'^(?:typedef struct.*icon_path_t;|static const icon_path_t)', s, flags=re.M)
    s = s[:t.start()] + '\n'.join(data) + '\n' + s[t.start():]
    e = s.rindex('};\n#endif')
    return s[:e] + '\n'.join(rows) + '\n' + s[e:]


def sheet(out):
    from PIL import Image, ImageDraw
    k, cell = 8, 224
    img = Image.new('RGB', (cell * 6, cell * ((len(ICONS) + 5) // 6)), (0, 0, 0))
    d = ImageDraw.Draw(img)
    for i, shapes in enumerate(ICONS.values()):
        ox, oy = i % 6 * cell + 16, i // 6 * cell + 16
        for p, cut in shapes: d.polygon([(ox + x * k, oy + y * k) for x, y in p], fill=(0, 0, 0) if cut else (230, 230, 230))
    img.save(out)


if __name__ == '__main__':
    if '--sheet' in sys.argv: sheet(sys.argv[sys.argv.index('--sheet') + 1]); sys.exit()
    want = made()
    if '--check' in sys.argv:
        if open(HEADER, encoding='utf-8').read() != want: sys.exit('fig_icons.h is not what tools/gen-icons.py writes: run it')
        sys.exit()
    open(HEADER, 'w', encoding='utf-8', newline='\n').write(want)
    print(f'{len(ICONS)} icons in {os.path.relpath(HEADER, ROOT)}')
