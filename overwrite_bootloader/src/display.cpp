#include "display.hpp"
#include "recovery_fonts_data.hpp"

volatile uint16_t* const Display::LCD_CMD  = reinterpret_cast<volatile uint16_t*>(0x60000000);
volatile uint16_t* const Display::LCD_DATA = reinterpret_cast<volatile uint16_t*>(0x60020000);

namespace {

constexpr uintptr_t RCC_BASE      = 0x58024400;
volatile uint32_t* const RCC_AHB3ENR = reinterpret_cast<volatile uint32_t*>(RCC_BASE + 0xD4);
volatile uint32_t* const RCC_AHB4ENR = reinterpret_cast<volatile uint32_t*>(RCC_BASE + 0xE0);
volatile uint32_t* const RCC_D1CCIPR = reinterpret_cast<volatile uint32_t*>(RCC_BASE + 0x4C);
volatile uint32_t* const RCC_APB4ENR = reinterpret_cast<volatile uint32_t*>(RCC_BASE + 0xF4);
constexpr uint32_t RCC_AHB3ENR_FMCEN = (1u << 12);
constexpr uint32_t RCC_APB4ENR_SYSCFGEN = (1u << 1);
constexpr uint32_t RCC_D1CCIPR_FMCSEL_MASK = 0x3; // 00 = rcc_hclk3

volatile uint32_t* const SYSCFG_CCCSR = reinterpret_cast<volatile uint32_t*>(0x58000420);
constexpr uint32_t SYSCFG_CCCSR_EN    = (1u << 0);
constexpr uint32_t SYSCFG_CCCSR_READY = (1u << 8);
constexpr uint32_t RCC_AHB4ENR_GPIOA_E = 0x1F; // GPIOA..GPIOE

constexpr uintptr_t FMC_BASE = 0x52004000;
volatile uint32_t* const FMC_BCR1  = reinterpret_cast<volatile uint32_t*>(FMC_BASE + 0x000);
volatile uint32_t* const FMC_BTR1  = reinterpret_cast<volatile uint32_t*>(FMC_BASE + 0x004);
volatile uint32_t* const FMC_BWTR1 = reinterpret_cast<volatile uint32_t*>(FMC_BASE + 0x104);
constexpr uint32_t FMC_BCR1_FMCEN = (1u << 31);

enum Port : uint8_t { A = 0, B, C, D, E };

struct GpioRegs {
    uint32_t MODER, OTYPER, OSPEEDR, PUPDR, IDR, ODR, BSRR, LCKR, AFR[2];
};

inline volatile GpioRegs* gpio(Port port) {
    return reinterpret_cast<volatile GpioRegs*>(0x58020000u + 0x400u * port);
}

inline void setField(volatile uint32_t& reg, unsigned shift, unsigned width, uint32_t value) {
    const uint32_t mask = ((1u << width) - 1u) << shift;
    reg = (reg & ~mask) | ((value << shift) & mask);
}

constexpr uint32_t MODE_INPUT  = 0;
constexpr uint32_t MODE_OUTPUT = 1;
constexpr uint32_t MODE_AF     = 2;

struct FmcPin { Port port; uint8_t pin; uint8_t af; };

// FMC data bus D0..D15, NOE, NWE, NE1 and A16.
constexpr FmcPin FMC_PINS[] = {
    {A, 4, 12}, {A, 5, 12}, {B, 14, 12}, {B, 15, 12},
    {C, 0, 1},  {C, 7, 9},  {C, 12, 1},
    {D, 0, 12}, {D, 1, 12}, {D, 2, 1},  {D, 4, 12}, {D, 5, 12},
    {D, 8, 12}, {D, 9, 12}, {D, 10, 12}, {D, 11, 12}, {D, 14, 12}, {D, 15, 12},
    {E, 7, 12}, {E, 8, 12},
};

struct Pin { Port port; uint8_t pin; };
constexpr Pin PANEL_CONTROL_PINS[] = { {E, 4}, {E, 5}, {C, 13} }; // power / reset, driven high
constexpr Pin TEARING_EFFECT_PIN = {B, 1};
constexpr Pin BACKLIGHT_PIN      = {D, 3};

void delay_us(uint32_t us) {
    volatile uint32_t* const SYST_CSR = reinterpret_cast<volatile uint32_t*>(0xE000E010);
    volatile uint32_t* const SYST_RVR = reinterpret_cast<volatile uint32_t*>(0xE000E014);
    volatile uint32_t* const SYST_CVR = reinterpret_cast<volatile uint32_t*>(0xE000E018);
    *SYST_RVR = 480u - 1u;   // 480 ticks = 1 µs at 480 MHz
    *SYST_CVR = 0u;
    *SYST_CSR = 0x05u;
    for (uint32_t i = 0; i < us; ++i) {
        while ((*SYST_CSR & (1u << 16)) == 0u) { __asm__ volatile ("nop"); }
    }
    *SYST_CSR = 0u;
}

void backlight_set_level(uint8_t level) {
    constexpr uint8_t  MAX = 15u;
    if (level > MAX) level = MAX;
    volatile GpioRegs* gd = gpio(Port::D);
    gd->BSRR = (1u << 3u);                              // drive high
    delay_us(50u);
    const uint32_t pulses = static_cast<uint32_t>((MAX + MAX + 1u - level) & MAX);
    for (uint32_t i = 0; i < pulses; ++i) {
        gd->BSRR = (1u << (3u + 16u));                  // low
        delay_us(20u);
        gd->BSRR = (1u << 3u);                          // high
        delay_us(20u);
    }
}

void configureFmcPin(const FmcPin& p) {
    volatile GpioRegs* g = gpio(p.port);
    setField(g->AFR[p.pin >> 3], (p.pin & 7) * 4, 4, p.af);
    setField(g->OTYPER, p.pin, 1, 0);          // push-pull
    setField(g->OSPEEDR, p.pin * 2, 2, 1);     // medium speed
    setField(g->PUPDR, p.pin * 2, 2, 0);       // no pull
    setField(g->MODER, p.pin * 2, 2, MODE_AF);
}

void driveHigh(const Pin& p) {
    volatile GpioRegs* g = gpio(p.port);
    g->BSRR = (1u << p.pin);                   // latch high before enabling output
    setField(g->OTYPER, p.pin, 1, 0);
    setField(g->PUPDR, p.pin * 2, 2, 0);
    setField(g->MODER, p.pin * 2, 2, MODE_OUTPUT);
}

} // namespace

void delay_ms(uint32_t ms) {
    volatile uint32_t* const SYST_CSR = reinterpret_cast<volatile uint32_t*>(0xE000E010);
    volatile uint32_t* const SYST_RVR = reinterpret_cast<volatile uint32_t*>(0xE000E014);
    volatile uint32_t* const SYST_CVR = reinterpret_cast<volatile uint32_t*>(0xE000E018);

    // 480,000 ticks = 1ms at 480 MHz (STM32H7 core clock)
    *SYST_RVR = 480000 - 1;
    *SYST_CVR = 0;
    *SYST_CSR = 0x05; // ENABLE | CLKSOURCE

    for (uint32_t i = 0; i < ms; ++i) {
        while ((*SYST_CSR & (1 << 16)) == 0) {
            __asm__ volatile ("nop");
        }
    }
    *SYST_CSR = 0;
}

void Display::init() {
    // 1. Clocks for the FMC and the GPIO ports it (and the panel) use.
    *RCC_AHB4ENR |= RCC_AHB4ENR_GPIOA_E;
    *RCC_AHB3ENR |= RCC_AHB3ENR_FMCEN;
    (void)*RCC_AHB3ENR; // read back so the clock is running before first access
    __asm__ volatile ("dsb sy");
    *FMC_BCR1 &= ~FMC_BCR1_FMCEN;
    __asm__ volatile ("dsb sy");
    *RCC_D1CCIPR &= ~RCC_D1CCIPR_FMCSEL_MASK;
    __asm__ volatile ("dsb sy");

    // I/O compensation cell.
    *RCC_APB4ENR |= RCC_APB4ENR_SYSCFGEN;
    (void)*RCC_APB4ENR;
    *SYSCFG_CCCSR |= SYSCFG_CCCSR_EN;
    for (uint32_t i = 0; i < 1000000u && !(*SYSCFG_CCCSR & SYSCFG_CCCSR_READY); ++i) {
        __asm__ volatile ("nop");
    }

    // 2. FMC pins to their alternate function.
    for (const FmcPin& p : FMC_PINS) {
        configureFmcPin(p);
    }

    // 3. Panel power.
    for (const Pin& p : PANEL_CONTROL_PINS) {
        driveHigh(p);
    }
    {
        volatile GpioRegs* g = gpio(TEARING_EFFECT_PIN.port);
        setField(g->OSPEEDR, TEARING_EFFECT_PIN.pin * 2, 2, 1);
        setField(g->PUPDR, TEARING_EFFECT_PIN.pin * 2, 2, 0);
        setField(g->MODER, TEARING_EFFECT_PIN.pin * 2, 2, MODE_INPUT);
    }
    // Backlight on before talking to the panel: if the screen lights
    // up but stays black, execution got at least this far.
    driveHigh(BACKLIGHT_PIN);
    delay_ms(120);

    // 4. FMC bank 1: SRAM, 16-bit, write enable, extended mode (separate write
    //    timings), async mode A. FMCEN is still 0 from step 1.
    *FMC_BCR1  = (1u << 14)   // EXTMOD
               | (1u << 12)   // WREN
               | (1u << 7)    // reserved, reset value 1
               | (1u << 4)    // MWID = 16 bit
               | (1u << 0);   // MBKEN
    *FMC_BTR1  = 0x0FF00000u  // reserved / CLKDIV / DATLAT at reset values
               | (0x43u << 8) // DATAST (read)
               | (0u << 4)    // ADDHLD
               | 0xFu;        // ADDSET (read)
    *FMC_BWTR1 = 0x0FF00000u
               | (12u << 8)   // DATAST (write)
               | (0u << 4)    // ADDHLD
               | 12u;         // ADDSET (write)
    *FMC_BCR1 |= FMC_BCR1_FMCEN;
    __asm__ volatile ("dsb sy\nisb");

    // 5. Panel: software reset, sleep out, pixel format, orientation.
    writeCommand(0x01);  // SWRESET
    delay_ms(5);
    writeCommand(0x11);  // SLPOUT
    delay_ms(120);

    // Read panel ID to select per-variant gamma and voltage tables.
    writeCommand(0x04);  // RDDID
    (void)*LCD_DATA;     // first byte is a dummy read
    uint32_t panelId = 0u;
    for (int i = 0; i < 3; ++i)
        panelId = (panelId << 8) | (*LCD_DATA & 0xFFu);

    writeCommand(0x3A); writeData(0x55u);  // COLMOD: 16-bit RGB565 (MCU + RGB both 5-6-5)
    writeCommand(0x35); writeData(0x00u);  // TEON: tearing effect line on (V-blank only)
    writeCommand(0x36); writeData(0xA0u);  // MADCTL: landscape

    // Per-panel voltage and gamma calibration.
    int         full       = -1;
    uint8_t     frame_rate = 0x05u;
    int         pos_gamma  = -1;
    int         neg_gamma  = -1;
    switch (panelId) {
        case 0x4E4101u: case 0x4E4105u: case 0x4E4106u: case 0x4E4801u:
            frame_rate = 0x1Eu; pos_gamma = 0; neg_gamma = 0; break;
        case 0x4E4102u:
            full = 0; frame_rate = 0x05u; pos_gamma = 1; neg_gamma = 1; break;
        case 0x4E4601u:
            frame_rate = 0x05u; pos_gamma = 4; neg_gamma = 4; break;
        case 0x4E4901u: case 0x4E4902u:
            full = 1; frame_rate = 0x0Fu; pos_gamma = 5; neg_gamma = 6; break;
        case 0x4E5401u:
            full = 0; frame_rate = 0x05u; pos_gamma = 2; neg_gamma = 3; break;
        default: break;
    }

    if (full >= 0) {
        static const uint8_t voltages[2][3] = {
            { 0x35u, 0x3Cu, 0x10u },   // variant 0
            { 0x57u, 0x1Cu, 0x0Fu },   // variant 1
        };
        static const uint8_t porch[5]   = { 0x0Cu, 0x0Cu, 0x00u, 0x33u, 0x33u };
        static const uint8_t pwctrl[2]  = { 0xA4u, 0xA1u };
        const uint8_t c0 = 0x2Cu, c2 = 0x01u, c4 = 0x20u;
        writeCommand(0xB2u); for (int i = 0; i < 5; ++i) writeData(porch[i]);
        writeCommand(0xC0u); writeData(c0);
        writeCommand(0xC2u); writeData(c2);
        writeCommand(0xC4u); writeData(c4);
        writeCommand(0xD0u); writeData(pwctrl[0]); writeData(pwctrl[1]);
        writeCommand(0xB7u); writeData(voltages[full][0]);  // GVDD
        writeCommand(0xBBu); writeData(voltages[full][1]);  // VCOMS
        writeCommand(0xC3u); writeData(voltages[full][2]);  // VRH
    }
    writeCommand(0xC6u); writeData(frame_rate);  // FRCTRL2

    if (pos_gamma >= 0) {
        static const uint8_t gamma[7][14] = {
            { 0xA2,0x0A,0x11,0x0A,0x0C,0x1A,0x34,0x22,0x4D,0x28,0x15,0x13,0x29,0x2D },
            { 0xF0,0x09,0x0F,0x08,0x07,0x03,0x28,0x11,0x3C,0x17,0x12,0x11,0x28,0x2D },
            { 0xF0,0x0D,0x12,0x09,0x08,0x14,0x2D,0x22,0x43,0x38,0x17,0x19,0x2C,0x30 },
            { 0xF0,0x09,0x0D,0x0A,0x09,0x05,0x29,0x43,0x40,0x39,0x18,0x16,0x2E,0x2E },
            { 0xC4,0x0C,0x13,0x0C,0x0E,0x3C,0x36,0x44,0x4F,0x3A,0x17,0x15,0x2B,0x2F },
            { 0xF0,0x02,0x08,0x06,0x07,0x06,0x31,0x43,0x48,0x36,0x12,0x12,0x2B,0x34 },
            { 0xF0,0x08,0x0C,0x0B,0x09,0x23,0x31,0x33,0x47,0x37,0x14,0x14,0x2C,0x32 },
        };
        writeCommand(0xE0u); for (int i = 0; i < 14; ++i) writeData(gamma[pos_gamma][i]);
        writeCommand(0xE1u); for (int i = 0; i < 14; ++i) writeData(gamma[neg_gamma][i]);
    }

    // Clear GRAM before the panel is switched on so no garbage is shown.
    clear(Color::Black);

    writeCommand(0x21u);  // INVON: required by this panel for correct colors
    writeCommand(0x29u);  // DISPON
    delay_ms(20);

    // Dim backlight to level 10/15.  The LED driver (PD3) starts at max after
    // driveHigh() above; backlight_set_level sends the right number of pulses
    // to advance it to the requested level.
    backlight_set_level(10u);

    // Reset address window to full screen.
    setWindow(0, 0, WIDTH - 1, HEIGHT - 1);
}

void Display::setWindow(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1) {
    // Column address set (CASET)
    writeCommand(0x2A);
    writeData(x0 >> 8);
    writeData(x0 & 0xFF);
    writeData(x1 >> 8);
    writeData(x1 & 0xFF);

    // Row address set (RASET)
    writeCommand(0x2B);
    writeData(y0 >> 8);
    writeData(y0 & 0xFF);
    writeData(y1 >> 8);
    writeData(y1 & 0xFF);

    // Memory write (RAMWR)
    writeCommand(0x2C);
}

void Display::clear(uint16_t color) {
    fillRect(0, 0, WIDTH, HEIGHT, color);
}


void Display::fillRect(int x, int y, int w, int h, uint16_t color) {
    if (x >= WIDTH || y >= HEIGHT || w <= 0 || h <= 0) return;
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > WIDTH)  { w = WIDTH - x; }
    if (y + h > HEIGHT) { h = HEIGHT - y; }
    if (w <= 0 || h <= 0) return;

    setWindow(static_cast<uint16_t>(x), static_cast<uint16_t>(y),
              static_cast<uint16_t>(x + w - 1), static_cast<uint16_t>(y + h - 1));

    uint32_t total = static_cast<uint32_t>(w) * static_cast<uint32_t>(h);
    while (total--) {
        *LCD_DATA = color;
    }
}

void Display::drawRect(int x, int y, int w, int h, uint16_t color) {
    fillRect(x, y, w, 1, color);
    fillRect(x, y + h - 1, w, 1, color);
    fillRect(x, y, 1, h, color);
    fillRect(x + w - 1, y, 1, h, color);
}

void Display::fillRoundedRect(int x, int y, int w, int h, uint16_t color, uint16_t bg) {
    static constexpr uint8_t inset[12] = {8, 6, 5, 4, 3, 3, 2, 2, 1, 1, 0, 0};
    fillRect(x, y, w, h, color);
    for (int row = 0; row < 12; ++row) {
        const int pad = inset[row];
        if (!pad) continue;
        fillRect(x,             y + row,             pad, 1, bg);
        fillRect(x + w - pad,   y + row,             pad, 1, bg);
        fillRect(x,             y + h - 1 - row,     pad, 1, bg);
        fillRect(x + w - pad,   y + h - 1 - row,     pad, 1, bg);
    }
}

uint16_t Display::blend565(uint16_t fg, uint16_t bg, uint8_t alpha) {
    const uint16_t inv = static_cast<uint16_t>(15u - alpha);
    const uint16_t r = static_cast<uint16_t>(
        ((((fg >> 11) & 31u) * alpha + ((bg >> 11) & 31u) * inv + 7u) / 15u) << 11);
    const uint16_t g = static_cast<uint16_t>(
        ((((fg >> 5)  & 63u) * alpha + ((bg >> 5)  & 63u) * inv + 7u) / 15u) << 5);
    const uint16_t b = static_cast<uint16_t>(
        (((fg & 31u) * alpha + (bg & 31u) * inv + 7u) / 15u));
    return static_cast<uint16_t>(r | g | b);
}

void Display::drawText(int x, int y, const char* text, unsigned font_index,
                       uint16_t fg, uint16_t bg, int clip_x) {
    const recovery_font_t* font = get_recovery_font(font_index);
    int cx = x, cy = y;
    bool at_word_start = true;

    while (*text) {
        const uint8_t code = static_cast<uint8_t>(*text);

        // Explicit newline
        if (code == '\n') {
            cx = x; cy += font->line_height; ++text;
            at_word_start = true; continue;
        }

        // Space: skip if at the left margin (after a wrap), otherwise advance
        if (code == ' ') {
            if (cx == x) { ++text; continue; }
            cx += font->glyphs[0].advance;  // glyphs[0] = ' '
            ++text;
            at_word_start = true; continue;
        }

        // At the start of a word, look ahead and wrap if the word doesn't fit
        if (at_word_start && cx > x) {
            int word_w = 0;
            for (const char* q = text; *q && *q != ' ' && *q != '\n'; ++q) {
                uint8_t wc = static_cast<uint8_t>(*q);
                if (wc < 0x20u || wc > 0x7Eu) wc = '?';
                word_w += font->glyphs[wc - 0x20u].advance;
            }
            if (cx + word_w > clip_x) {
                cx = x; cy += font->line_height;
            }
        }
        at_word_start = false;

        const uint8_t ch = (code < 0x20u || code > 0x7Eu) ? static_cast<uint8_t>('?') : code;
        const recovery_glyph_t& g = font->glyphs[ch - 0x20u];
        const int gx = cx + g.left;
        const int gy = cy + g.top;
        if (g.width && g.height && gx >= 0 && gy >= 0 &&
            gx + g.width <= WIDTH && gy + g.height <= HEIGHT) {
            setWindow(static_cast<uint16_t>(gx), static_cast<uint16_t>(gy),
                      static_cast<uint16_t>(gx + g.width  - 1),
                      static_cast<uint16_t>(gy + g.height - 1));
            const uint32_t npix = static_cast<uint32_t>(g.width) * g.height;
            for (uint32_t i = 0; i < npix; ++i) {
                const uint8_t packed = font->bits[g.offset + i / 2u];
                const uint8_t alpha  = (packed >> ((i & 1u) * 4u)) & 0xFu;
                *LCD_DATA = blend565(fg, bg, alpha);
            }
        }
        cx += g.advance;
        ++text;
    }
}
