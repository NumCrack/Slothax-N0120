#!/usr/bin/env python3
"""Generate recovery_fonts_data.hpp from TTF files.

Run from the overwrite_bootloader/ directory:
  python3 generate_fonts.py
Requires Pillow:  pip install Pillow
"""
from PIL import ImageFont
import os, sys

FONTS_DIR = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                         '..', 'recovery', 'fonts')
MEDIUM   = os.path.join(FONTS_DIR, 'PlusJakartaSans-Medium.ttf')
SEMIBOLD = os.path.join(FONTS_DIR, 'PlusJakartaSans-SemiBold.ttf')

FONT_SPECS = [
    # (c_prefix,    ttf_path,  size_px)
    ('font_small',  MEDIUM,    10),
    ('font_body',   MEDIUM,    13),
    ('font_title',  SEMIBOLD,  16),
]

ASCII_FIRST = 0x20
ASCII_LAST  = 0x7E


def quant(v: int) -> int:
    """Convert 0-255 grayscale to 0-15 alpha."""
    return min(15, (v * 15 + 127) // 255)


def rasterize(ttf_path: str, size_px: int):
    font = ImageFont.truetype(ttf_path, size_px)
    ascent, descent = font.getmetrics()
    line_height = ascent + descent

    glyphs = []
    bits   = bytearray()

    for code in range(ASCII_FIRST, ASCII_LAST + 1):
        ch = chr(code)

        bbox_ls = font.getbbox(ch, anchor='ls')
        mask    = font.getmask(ch, mode='L')
        w, h    = mask.size

        bear_x  = int(bbox_ls[0])
        bear_y  = int(bbox_ls[1])
        advance = max(1, int(round(font.getlength(ch))))

        bear_x = max(-128, min(127, bear_x))
        bear_y = max(-128, min(127, bear_y))
        advance = min(255, advance)

        offset = len(bits)

        if w > 0 and h > 0:
            pixels  = list(mask)
            n_bytes = (w * h + 1) // 2
            for i in range(n_bytes):
                p0 = quant(pixels[2 * i])     if 2 * i     < len(pixels) else 0
                p1 = quant(pixels[2 * i + 1]) if 2 * i + 1 < len(pixels) else 0
                bits.append(p0 | (p1 << 4))
        else:
            w = h = 0

        glyphs.append((w, h, bear_x, bear_y, advance, offset))

    return glyphs, bytes(bits), line_height


def emit_bytes(name: str, data: bytes) -> str:
    rows = []
    row  = []
    for i, b in enumerate(data):
        row.append(f'0x{b:02X}')
        if len(row) == 16 or i == len(data) - 1:
            rows.append('    ' + ', '.join(row) + ',')
            row = []
    return f'static const uint8_t {name}[] = {{\n' + '\n'.join(rows) + '\n};\n'


def emit_glyphs(name: str, glyphs: list) -> str:
    rows = [f'    // w    h   lx   ty  adv  pad  offset']
    for w, h, lx, ty, adv, off in glyphs:
        rows.append(f'    {{ {w:3}, {h:3}, {lx:4}, {ty:4}, {adv:3},   0, 0x{off:06X} }},')
    return (f'static const recovery_glyph_t {name}[{len(glyphs)}] = {{\n'
            + '\n'.join(rows) + '\n};\n')


def main():
    output_path = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                               'recovery_fonts_data.hpp')

    out = [
        '// GENERATED FILE — do not edit.  Run generate_fonts.py to regenerate.',
        '#pragma once',
        '#include "recovery_fonts.hpp"',
        '',
    ]

    table_entries = []

    for prefix, ttf_path, size_px in FONT_SPECS:
        print(f'Rasterizing {prefix} ({size_px} px) …', flush=True)
        glyphs, bits, lh = rasterize(ttf_path, size_px)
        table_entries.append((f'{prefix}_glyphs', f'{prefix}_bits', lh))
        out.append(emit_bytes(f'{prefix}_bits', bits))
        out.append(emit_glyphs(f'{prefix}_glyphs', glyphs))
        print(f'  {len(glyphs)} glyphs, {len(bits)} B bitmap data, line_height={lh}')

    # Font table
    rows = [f'    {{ {g}, {b}, {lh} }},' for g, b, lh in table_entries]
    out.append('static const recovery_font_t recovery_fonts_table[UI_FONT_COUNT] = {\n'
               + '\n'.join(rows) + '\n};\n')

    out.append('static inline const recovery_font_t* get_recovery_font(unsigned idx) {')
    out.append('    return &recovery_fonts_table[idx < UI_FONT_COUNT ? idx : UI_FONT_BODY];')
    out.append('}')
    out.append('')

    with open(output_path, 'w') as f:
        f.write('\n'.join(out) + '\n')
    print(f'Written {output_path}')


if __name__ == '__main__':
    main()
