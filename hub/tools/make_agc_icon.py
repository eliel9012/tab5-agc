#!/usr/bin/env python3
"""Draws the Apollo AGC icons (a DSKY: lamp panel, green EL display, keypad,
Win95 style) and writes src/icons95_agc.h in the Icon95 RLE format of icons95.h."""
import os

PAL = {  # char -> RGB565
    'k': 0x0000,  # outline, EL panel
    'd': 0x4208,  # keys
    'g': 0x8410,  # shadow, lamps off
    'l': 0xc618,  # body
    'w': 0xffff,  # highlight, white lamp
    'a': 0xfd20,  # amber lamp
    'G': 0x07e0,  # EL segments
}


def canvas(w, h):
    return [['.'] * w for _ in range(h)]


def rect(g, x0, y0, x1, y1, c):
    for y in range(y0, y1 + 1):
        for x in range(x0, x1 + 1):
            g[y][x] = c


def body(g, x0, y0, x1, y1):
    rect(g, x0, y0, x1, y1, 'k')
    rect(g, x0 + 1, y0 + 1, x1 - 1, y1 - 1, 'l')
    rect(g, x0 + 1, y0 + 1, x1 - 1, y0 + 1, 'w')
    rect(g, x0 + 1, y0 + 1, x0 + 1, y1 - 1, 'w')
    rect(g, x0 + 1, y1 - 1, x1 - 1, y1 - 1, 'g')
    rect(g, x1 - 1, y0 + 1, x1 - 1, y1 - 1, 'g')


def icon32():
    g = canvas(32, 32)
    body(g, 0, 2, 31, 31)
    left, right = 'wggg', 'gagg'
    for i in range(4):
        rect(g, 3, 5 + 3 * i, 5, 6 + 3 * i, left[i])
        rect(g, 7, 5 + 3 * i, 9, 6 + 3 * i, right[i])
    rect(g, 12, 4, 29, 16, 'k')
    rect(g, 14, 5, 17, 7, 'G')        # COMP ACTY
    rect(g, 24, 6, 27, 6, 'G')        # PROG
    rect(g, 14, 9, 17, 9, 'G')        # VERB
    rect(g, 24, 9, 27, 9, 'G')        # NOUN
    for y in (12, 14):                # R1, R2
        rect(g, 15, y, 27, y, 'G')
    for r in range(3):
        for c in range(7):
            rect(g, 2 + 4 * c, 19 + 4 * r, 4 + 4 * c, 21 + 4 * r, 'd')
    return g


def icon16():
    g = canvas(16, 16)
    body(g, 0, 1, 15, 15)
    for i, (a, b) in enumerate(zip('wgg', 'gag')):
        g[3 + 2 * i][2] = g[3 + 2 * i][3] = a
        g[3 + 2 * i][4] = b
    rect(g, 6, 2, 13, 8, 'k')
    rect(g, 11, 3, 12, 3, 'G')
    rect(g, 7, 5, 12, 5, 'G')
    rect(g, 7, 7, 12, 7, 'G')
    for r in range(2):
        for c in range(4):
            rect(g, 2 + 3 * c, 10 + 2 * r, 3 + 3 * c, 10 + 2 * r, 'd')
    return g


def encode(name, grid):
    rows = [''.join(r) for r in grid]
    h, w = len(rows), len(rows[0])
    used = []
    for r in rows:
        for c in r:
            if c != '.' and c not in used:
                used.append(c)
    assert len(used) <= 15
    idx = {c: i + 1 for i, c in enumerate(used)}
    idx['.'] = 0
    out = []
    for r in rows:
        x = 0
        while x < w:
            c, n = r[x], 1
            while x + n < w and r[x + n] == c and n < 16:
                n += 1
            out.append(idx[c] << 4 | (n - 1))
            x += n
    pal = ', '.join('0x%04x' % PAL[c] for c in used)
    rle = ', '.join('0x%02x' % b for b in out)
    return (f"static const uint16_t {name}_PAL[] = {{{pal}}};\n"
            f"static const uint8_t {name}_RLE[] = {{{rle}}};\n"
            f"static const Icon95 {name} = {{{w}, {h}, {len(used)}, {name}_PAL, {name}_RLE}};\n")


here = os.path.dirname(os.path.abspath(__file__))
dst = os.path.join(here, '..', 'src', 'icons95_agc.h')
with open(dst, 'w') as f:
    f.write("// Apollo AGC icons, drawn by tools/make_agc_icon.py (original pixel art).\n"
            "#pragma once\n#include \"icons95.h\"\n\n")
    f.write(encode('ICO95_AGC_32', icon32()) + "\n")
    f.write(encode('ICO95_AGC_16', icon16()))
for g in (icon32(), icon16()):
    print('\n'.join(''.join(r) for r in g))
print('wrote', dst)
