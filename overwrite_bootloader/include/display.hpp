#pragma once

#include <stdint.h>
#include "recovery_fonts.hpp"

namespace Color {
    constexpr uint16_t rgb(uint8_t r, uint8_t g, uint8_t b) {
        return static_cast<uint16_t>(((r & 0xF8u) << 8) | ((g & 0xFCu) << 3) | (b >> 3));
    }

    constexpr uint16_t Background = rgb(23, 23, 23);
    constexpr uint16_t Surface    = rgb(38, 38, 38);
    constexpr uint16_t Track      = rgb(64, 64, 64);
    constexpr uint16_t Text       = rgb(245, 245, 245);
    constexpr uint16_t Secondary  = rgb(163, 163, 163);
    constexpr uint16_t Accent     = rgb(56, 189, 248);
    constexpr uint16_t Red        = rgb(244, 63, 94);
    constexpr uint16_t Green      = rgb(5, 150, 105);
    constexpr uint16_t Yellow     = rgb(255, 184, 0);
    constexpr uint16_t Black      = rgb(0, 0, 0);
}

void delay_ms(uint32_t ms);

extern "C" void debug_led(bool red, bool green, bool blue);

class Display {
public:
    static constexpr int WIDTH  = 320;
    static constexpr int HEIGHT = 240;

    static volatile uint16_t* const LCD_CMD;
    static volatile uint16_t* const LCD_DATA;

    Display() = default;

    void init();
    void setWindow(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1);
    void clear(uint16_t color = Color::Black);
    void fillRect(int x, int y, int w, int h, uint16_t color);
    void drawRect(int x, int y, int w, int h, uint16_t color);
    void fillRoundedRect(int x, int y, int w, int h, uint16_t color, uint16_t bg);

    static uint16_t blend565(uint16_t fg, uint16_t bg, uint8_t alpha);

    // font_index: UI_FONT_SMALL / UI_FONT_BODY / UI_FONT_TITLE.
    void drawText(int x, int y, const char* text, unsigned font_index,
                  uint16_t fg, uint16_t bg, int clip_x = WIDTH);

private:
    static inline void writeCommand(uint8_t cmd)  { *LCD_CMD  = cmd;  }
    static inline void writeData(uint16_t data)   { *LCD_DATA = data; }
};
