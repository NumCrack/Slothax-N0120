#pragma once
#include <stdint.h>

struct recovery_glyph_t {
    uint8_t  width;
    uint8_t  height;
    int8_t   left;
    int8_t   top;      // offset from baseline to glyph top (negative = above baseline)
    uint8_t  advance;
    uint8_t  _pad;
    uint32_t offset;   // byte offset into the font's bits array
};

struct recovery_font_t {
    const recovery_glyph_t* glyphs;      // 95 entries: glyphs[code - 0x20]
    const uint8_t*          bits;        // 4-bit alpha pairs, low nibble = even pixel
    uint8_t                 line_height;
};

static constexpr unsigned UI_FONT_SMALL = 0;
static constexpr unsigned UI_FONT_BODY  = 1;
static constexpr unsigned UI_FONT_TITLE = 2;
static constexpr unsigned UI_FONT_COUNT = 3;
