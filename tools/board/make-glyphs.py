#!/usr/bin/env python3
"""The glyph store (core/glyphs.c), full before the board first starts: every letter and icon the simulator's scenarios
draw, and the letters any text may need, rasterised here instead of on the board the first time each shows.

  make-glyphs.py HOST OUT.bin           HOST: the simulator built for the board (make -C tools/host BOARD=…)

OUT.bin goes to the "glyphs" partition (partitions-c6-16mb.csv: 0xa60000), once: a firmware with the same fonts keeps it.
"""
import concurrent.futures, glob, os, struct, subprocess, sys, tempfile

FIGOS = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
HOSTDIR = os.path.join(FIGOS, 'tools', 'host')
GSLOTS, GPROBE, SECTOR, TAB_AT = 8192, 48, 4096, 4096      # core/glyphs.c
DATA_AT = SECTOR + GSLOTS * 8
FREE = 0xFFFFFFFF
M = 0xFFFFFFFF


def mix(lo, hi):
    a = (lo * 0x9E3779B1 & M) ^ (hi * 0x85EBCA77 & M)
    a ^= a >> 15; a = a * 0xC2B2AE3D & M
    return a ^ a >> 13


def glyphs(store):
    """{(lo, hi8): the glyph's bytes, or None for one with nothing to draw}"""
    out = {}
    for i in range(GSLOTS):
        lo, w = struct.unpack_from('<II', store, TAB_AT + i * 8)
        if lo == FREE and w == FREE: continue
        at = (w & 0xFFFFFF) * 4
        if not at: out[lo, w >> 24] = None; continue
        out[lo, w >> 24] = bytes(store[at:at + struct.unpack_from('<H', store, at + LEN)[0]])
    return out


LEN = 4                                                     # ghdr_t.len's place


def merge(stores):
    head, all_ = stores[0][:16], {}
    for s in stores:
        if s[:16] != head: raise SystemExit('stores of different fonts or formats')
        for k, g in glyphs(s).items(): all_.setdefault(k, g)
    table, data = [None] * GSLOTS, bytearray()
    for (lo, hi), g in sorted(all_.items()):                # (the same letters, the same bytes: the image is reproducible)
        h = mix(lo, hi)
        for i in range(GPROBE):
            n = (h + i) % GSLOTS
            if table[n] is None: break
        else: raise SystemExit('the table is full: more GSLOTS')
        r = 0
        if g is not None:
            while len(data) % 4: data.append(0xFF)
            r = (DATA_AT + len(data)) // 4
            data += g
        table[n] = (lo, hi << 24 | r)
    tab = b''.join(struct.pack('<II', *(t or (FREE, FREE))) for t in table)
    out = bytearray(head.ljust(SECTOR, b'\xff') + tab + data)
    out += b'\xff' * (-len(out) % SECTOR)
    return out, len(all_)


def main():
    if len(sys.argv) != 3: raise SystemExit(__doc__)
    exe, out = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
    scns = sorted(glob.glob(os.path.join(HOSTDIR, 'scenarios', '*.scn')) + glob.glob(os.path.join(FIGOS, 'apps', '*', 'scenarios', '*.scn')))
    with tempfile.TemporaryDirectory() as tmp:
        letters = os.path.join(tmp, 'letters.scn')
        open(letters, 'w').write('wait 0.5\nglyphs\nwait 0.2\n')
        def one(i_s):
            i, s = i_s
            g = os.path.join(tmp, f'{i}.bin')
            subprocess.run([exe, 'run', s, '--out', os.path.join(tmp, str(i))], cwd=HOSTDIR, env={**os.environ, 'FIGOS_GLYPHS_OUT': g},
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            return open(g, 'rb').read() if os.path.isfile(g) else None
        with concurrent.futures.ThreadPoolExecutor(max(2, (os.cpu_count() or 4) * 3 // 4)) as ex:
            stores = [s for s in ex.map(one, enumerate([letters] + scns)) if s]
    if not stores: raise SystemExit(f'{exe} wrote no glyphs: is it a build with BANDS=1?')
    img, n = merge(stores)
    open(out, 'wb').write(img)
    print(f'{out}: {n} glyphs from {len(stores)} runs, {len(img) // 1024} KB')


if __name__ == '__main__': main()
