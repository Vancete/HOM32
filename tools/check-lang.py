#!/usr/bin/env python3
"""The words on screen and their translations (components/figos/include/fig_lang.h).

  tools/check-lang.py            fail on a word with no Spanish, a Spanish one nobody asks for, a table out of order, a
                                 translation that prints other values than its English, an EdgeButton's label over 11
                                 letters, a confirmation's over 17, and a word that reaches a screen without TR
  tools/check-lang.py --fix      put core/lang_es.c in order first
  tools/check-lang.py --new      also print an empty line of the table for each word that's missing

The code's English is the key, so a word that changes there needs its line changed here too.
"""
import glob, os, re, sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OS = os.path.join(ROOT, 'components', 'figos')
TABLE = os.path.join(OS, 'core', 'lang_es.c')
LIT = r'"(?:[^"\\\n]|\\.)*"'
EDGE_MAX = 11
SAID_MAX = 17                                              # a confirmation's words, along the bottom of the glass
# what is the same in every language: names, units, and what a format alone prints
SAME = re.compile(r'^(?:Wi-Fi|Zigbee|Thread|microSD|HOM32|UTC|AM|PM|AZ|09|az|SSID|dBm|MB|GB|min|am|pm|RH|px|AMOLED|CO\d+|IPS LCD|GC\w+|W|s|h|[^A-Za-z]|%[-+.#0-9]*l*[a-zA-Z%])*$')


def unescape(lit):
    """A C string literal's bytes (adjacent ones are joined by the caller)."""
    s, out, i = lit[1:-1], b'', 0
    simple = {'n': b'\n', 't': b'\t', 'r': b'\r', '"': b'"', "'": b"'", '\\': b'\\', '?': b'?'}
    while i < len(s):
        if s[i] != '\\': out += s[i].encode(); i += 1; continue
        m = re.match(r'\\x([0-9A-Fa-f]{2})', s[i:]) or re.match(r'\\([0-7]{1,3})', s[i:])
        if m: out += bytes([int(m.group(1), 16 if s[i + 1] == 'x' else 8)]); i += m.end(); continue
        out += simple[s[i + 1]]; i += 2
    return out


def blank_comments(src):
    """The source with its comments blanked, strings kept, every offset as it was."""
    def f(m): return m.group(0) if m.group(0)[0] in '"\'' else re.sub(r'[^\n]', ' ', m.group(0))
    return re.sub(LIT + r"|'(?:[^'\\\n]|\\.)+'|//[^\n]*|/\*.*?\*/", f, src, flags=re.S)


def span(code, i):
    """The text between the parenthesis at i and its own closing one, and where that is."""
    depth, j = 1, i + 1
    while depth and j < len(code):
        if code[j] == '"': j += re.match(LIT, code[j:]).end(); continue
        depth += code[j] in '([{'; depth -= code[j] in ')]}'; j += 1
    return code[i + 1:j - 1], j


def prints(b): return re.findall(rb'%[-+ #0]*[\d*]*(?:\.[\d*]+)?(?:hh|h|ll|l|z)?([diouxXeEfFgGcsp])', b.replace(b'%%', b''))
def show(b): return b.replace(b'\x04', b' > ').decode()


def table():
    src = open(TABLE, encoding='utf-8', newline='').read()
    rows = [(m.group(0), unescape(m.group(1)), unescape(m.group(2))) for m in re.finditer(r'^    \{ (' + LIT + r'), (' + LIT + r') \},\r?$', src, flags=re.M)]
    return src, rows


def fix():
    src, rows = table()
    lines = [r[0].rstrip('\r') for r in sorted(rows, key=lambda r: r[1])]
    nl = '\r\n' if '\r\n' in src else '\n'
    a, b = src.index(rows[0][0]), src.index(rows[-1][0]) + len(rows[-1][0].rstrip('\r'))
    open(TABLE, 'w', encoding='utf-8', newline='').write(src[:a] + nl.join(lines) + src[b:])


# where words come from: what sets a row, a dialog or a button, by the arguments and the fields that hold them
CALLS = r'\b(hub_row|hub_rows_begin|rows_begin|rows_add|row|does_row|fig_list_header|fig_list_subheader|fig_list_footer|fig_confirm_show|fig_text|fig_text_c|fig_text_mid|' \
        r'fig_text_layer|fig_edge_button|fig_edge_button_stacked|fig_compact_button|fig_notify|fig_notify_with|title)\s*\('
FIELDS = r'\.(?:title|text|label|sub|hint|action|too_short|head)\s*=\s*(' + LIT + ')'


def main():
    if hasattr(sys.stdout, 'reconfigure'): sys.stdout.reconfigure(encoding='utf-8')     # (Windows: the words have accents)
    if '--fix' in sys.argv: fix()
    src, rows = table()
    es, bad, used = {}, [], {}
    for i, (_, k, v) in enumerate(rows):
        if k in es: bad.append(f'twice in lang_es.c: "{show(k)}"')
        if i and rows[i - 1][1] >= k: bad.append(f'out of order in lang_es.c: "{show(k)}" (tools/check-lang.py --fix)')
        if prints(k) != prints(v): bad.append(f'"{show(k)}" and "{show(v)}" print different values')
        es[k] = v
    if len(rows) != src.count('\n    {'): bad.append('a line of lang_es.c that is not { "English", "Spanish" },')
    for path in sorted(sum((glob.glob(os.path.join(OS, d, '*.c')) for d in ('core', 'ui', 'sys', 'hub')), [])):
        name = os.path.relpath(path, ROOT).replace('\\', '/')
        if os.path.basename(path) in ('lang.c', 'lang_es.c'): continue
        code = blank_comments(open(path, encoding='utf-8').read())
        line = lambda pos: code.count('\n', 0, pos) + 1
        inside = []                                        # (from, to): what TR holds
        def key(k, pos, lit):
            used.setdefault(k, f'{name}:{line(pos)}')
            return k
        for m in re.finditer(r'\bTR(N|C)?\s*\(', code):
            text, end = span(code, m.end() - 1)
            if name.endswith('hwinfo.c'): continue        # (its TR is another)
            inside.append((m.start(), end))
            lits = [unescape(l) for l in re.findall(LIT, text)]
            if m.group(1) == 'C':
                if len(lits) != 2: bad.append(f'{name}:{line(m.start())}: TRC("which", "word")')
                else: key(lits[0] + b'\x04' + lits[1], m.start(), text)
            elif re.fullmatch(r'\s*(?:' + LIT + r'\s*)+', text): key(b''.join(lits), m.start(), text)
            elif lits: bad.append(f'{name}:{line(m.start())}: TR({text.strip()}): each word in a TR of its own')
        # EdgeButtons hold 11 letters, in every language
        edges = [span(code, m.end() - 1)[0] for m in re.finditer(r'\bfig_list_footer\s*\(|\bfig_edge_button(?:_stacked)?\s*\(', code)]
        edges += [m.group(0) for m in re.finditer(r'\.action\s*=\s*TR\([^)]*\)', code)]
        for m in re.finditer(r'\bconst char \*\w*edge\w*\s*\([^)]*\)\s*(\{)', code): edges += re.findall(r'return\b[^;]*;', span(code, m.start(1))[0])
        said = [span(code, m.end() - 1)[0] for m in re.finditer(r'\bfig_confirm_show\s*\(', code)]
        for e, most, what in [(e, EDGE_MAX, 'the EdgeButton') for e in edges] + [(e, SAID_MAX, 'the confirmation') for e in said]:
            for m in re.finditer(r'TR(C?)\((' + LIT + r')(?:, (' + LIT + r'))?\)', e):
                k = unescape(m.group(2)) + (b'\x04' + unescape(m.group(3)) if m.group(1) else b'')
                for w in (k.split(b'\x04')[-1], es.get(k, b'')):
                    if len(w.decode()) > most: bad.append(f'{name}: {what} "{show(w)}" has {len(w.decode())} letters: {most} at most')
        # words drawn as they are
        def raw(lit, pos):
            if any(a <= pos < b for a, b in inside) or SAME.match(unescape(lit).decode()): return
            bad.append(f'{name}:{line(pos)}: {lit} reaches the screen without TR')
        for m in re.finditer(CALLS, code):
            if re.search(r'\b(?:void|int|float|bool)\s+$', code[max(0, m.start() - 8):m.start()]): continue
            text, _ = span(code, m.end() - 1)
            for l in re.finditer(LIT, text): raw(l.group(0), m.end() + l.start())
        for m in re.finditer(FIELDS, code): raw(m.group(1), m.start(1))
    for k, at in sorted(used.items()):
        if k not in es:
            bad.append(f'{at}: no Spanish for "{show(k)}"')
            if '--new' in sys.argv: print('    { "%s", "" },' % k.decode().replace('\\', '\\\\').replace('"', '\\"').replace('\x04', '\\004').replace('\n', '\\n'))
    bad += [f'lang_es.c: nobody asks for "{show(k)}"' for k in es if k not in used]
    if bad: print('check-lang:', *bad, sep='\n  '); sys.exit(1)
    print(f'check-lang: {len(es)} words, in English and Spanish')


if __name__ == '__main__': main()
