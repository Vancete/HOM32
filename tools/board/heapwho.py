#!/usr/bin/env python3
"""heapwho.py ELF [LOG]: the console's `heapwho` lines (a build made with FIGOS_HEAPWHO=1) with each address as its
source line, summed by place, the largest first. LOG: a file with the lines (default: standard input)."""
import collections, glob, os, re, shutil, subprocess, sys


def addr2line():
    for pre in ('riscv32-esp-elf', 'xtensa-esp32s3-elf'):
        p = shutil.which(pre + '-addr2line')
        if p: yield p
        yield from glob.glob(os.path.expanduser(f'~/.espressif/tools/*/*/*/bin/{pre}-addr2line*'))


def main():
    if len(sys.argv) < 2: sys.exit(__doc__)
    text = open(sys.argv[2], encoding='utf-8', errors='replace').read() if len(sys.argv) > 2 else sys.stdin.read()
    rows = [(int(a), b) for a, b in re.findall(r'^@W (\d+) ([0-9a-f]{8})', text, re.M)]
    if not rows: sys.exit('no @W lines: is it a FIGOS_HEAPWHO=1 build?')
    riscv = open(sys.argv[1], 'rb').read(20)[18] == 0xF3
    tool = next((p for p in addr2line() if ('riscv' in os.path.basename(p)) == riscv), None)
    if not tool: sys.exit('no addr2line: install ESP-IDF\'s tools')
    adr = sorted({b for _, b in rows})
    where = {}
    out = subprocess.run([tool, '-pfiCse', sys.argv[1]] + [hex(int(a, 16) - 2) for a in adr], capture_output=True, text=True).stdout
    groups = re.split(r'\n(?! \(inlined by\))', out.rstrip('\n'))
    for a, g in zip(adr, groups): where[a] = ' < '.join(re.sub(r'^ ?\(inlined by\) ', '', l).replace(' at ', ' ') for l in g.split('\n'))
    tot, cnt = collections.Counter(), collections.Counter()
    for n, a in rows: tot[a] += n; cnt[a] += 1
    for a, n in tot.most_common(): print(f'{n:7d}  {cnt[a]:3d} x  {where.get(a, a)}')
    print(f'{sum(tot.values()):7d}  in all')


if __name__ == '__main__': main()
