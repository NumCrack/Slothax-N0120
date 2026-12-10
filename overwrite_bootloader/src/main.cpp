#include "display.hpp"

// Embedded stock bootloader binary (linked in as a raw binary)
extern "C" {
    extern const uint8_t boot_bin_start[];
}

struct DfuSegment {
    uint32_t address;
    uint32_t size;
    const uint8_t* data;
};

// STM32H7 Flash register interface (Bank 1) — base 0x52002000
constexpr uintptr_t FLASH_BASE = 0x52002000;

volatile uint32_t* const FLASH_KEYR      = reinterpret_cast<volatile uint32_t*>(FLASH_BASE + 0x04);
volatile uint32_t* const FLASH_OPTKEYR   = reinterpret_cast<volatile uint32_t*>(FLASH_BASE + 0x08);
volatile uint32_t* const FLASH_CR        = reinterpret_cast<volatile uint32_t*>(FLASH_BASE + 0x0C);
volatile uint32_t* const FLASH_SR        = reinterpret_cast<volatile uint32_t*>(FLASH_BASE + 0x10);
volatile uint32_t* const FLASH_CCR       = reinterpret_cast<volatile uint32_t*>(FLASH_BASE + 0x14);
volatile uint32_t* const FLASH_OPTCR     = reinterpret_cast<volatile uint32_t*>(FLASH_BASE + 0x18);
volatile uint32_t* const FLASH_OPTSR_CUR = reinterpret_cast<volatile uint32_t*>(FLASH_BASE + 0x1C);
volatile uint32_t* const FLASH_OPTCCR    = reinterpret_cast<volatile uint32_t*>(FLASH_BASE + 0x24);
volatile uint32_t* const FLASH_WPSN_CUR  = reinterpret_cast<volatile uint32_t*>(FLASH_BASE + 0x38);
volatile uint32_t* const FLASH_WPSN_PRG  = reinterpret_cast<volatile uint32_t*>(FLASH_BASE + 0x3C);
volatile uint32_t* const FLASH_BOOT_CUR  = reinterpret_cast<volatile uint32_t*>(FLASH_BASE + 0x40);
volatile uint32_t* const FLASH_BOOT_PRG  = reinterpret_cast<volatile uint32_t*>(FLASH_BASE + 0x44);

constexpr uint32_t ROM_BOOT_ADDRESS  = 0x1FF0;
constexpr uint32_t ROM_BOOT_ADDRESSES = ROM_BOOT_ADDRESS | (ROM_BOOT_ADDRESS << 16);

constexpr uint32_t FLASH_BOOT_ADDRESS = 0x0800;

volatile uint32_t* const RCC_APB4ENR = reinterpret_cast<volatile uint32_t*>(0x580244F4);
constexpr uint32_t RCC_SYSCFGEN      = (1u << 1);
volatile uint32_t* const SYSCFG_UR2  = reinterpret_cast<volatile uint32_t*>(0x58000708);
volatile uint32_t* const SYSCFG_UR3  = reinterpret_cast<volatile uint32_t*>(0x5800070C);

constexpr uint32_t FLASH_KEY1 = 0x45670123;
constexpr uint32_t FLASH_KEY2 = 0xCDEF89AB;
constexpr uint32_t OPTKEY1    = 0x08192A3B;
constexpr uint32_t OPTKEY2    = 0x4C5D6E7F;

constexpr uint32_t FLASH_CR_LOCK  = (1u << 0);
constexpr uint32_t FLASH_CR_PG    = (1u << 1);
constexpr uint32_t FLASH_CR_SER   = (1u << 2);
constexpr uint32_t FLASH_CR_START = (1u << 7);

constexpr uint32_t OPT_LOCK             = (1u << 0);
constexpr uint32_t OPT_START            = (1u << 1);
constexpr uint32_t OBL_LAUNCH           = (1u << 4);
constexpr uint32_t OPT_CLR_OPTCHANGEERR = (1u << 30);

constexpr uint32_t FLASH_SR_BSY    = (1u << 0);
constexpr uint32_t FLASH_SR_QW     = (1u << 2);
constexpr uint32_t FLASH_SR_WRPERR = (1u << 17);
constexpr uint32_t FLASH_SR_PGSERR = (1u << 18);
constexpr uint32_t FLASH_SR_STRBERR= (1u << 19);
constexpr uint32_t FLASH_SR_INCERR = (1u << 21);
constexpr uint32_t FLASH_SR_OPERR  = (1u << 22);

constexpr uint32_t FLASH_ERRORS = FLASH_SR_WRPERR | FLASH_SR_PGSERR | FLASH_SR_STRBERR |
                                  FLASH_SR_INCERR | FLASH_SR_OPERR | FLASH_SR_BSY | FLASH_SR_QW;

// UI layout
constexpr int CX = 12, CY = 36, CW = 296, CH = 198;     // main card
constexpr int TX = 28;                                  // text left margin inside card
constexpr int TY_TITLE = 58;                            // title baseline
constexpr int TY_DIV   = 67;                            // sub-title divider
constexpr int TY_BODY0 = 86;                            // first body line baseline
constexpr int TY_STEP  = 20;                            // body line pitch

static void hex32(uint32_t val, char* out) {
    const char hex[] = "0123456789ABCDEF";
    out[0] = '0'; out[1] = 'x';
    for (int i = 7; i >= 0; --i)
        out[2 + (7 - i)] = hex[(val >> (i * 4)) & 0xFu];
    out[10] = '\0';
}

static void draw_header(Display& d) {
    d.fillRect(0, 0, Display::WIDTH, 35, Color::Background);
    d.drawText(12,  20, "LIBREHAX",            UI_FONT_SMALL, Color::Accent,    Color::Background);
    d.drawText(100, 20, "Bootloader Overwrite", UI_FONT_SMALL, Color::Secondary, Color::Background);
    d.drawText(263, 20, "N0120",               UI_FONT_SMALL, Color::Secondary, Color::Background);
    d.fillRect(12, 28, Display::WIDTH - 24, 1, Color::Track);
}

static void draw_card(Display& d, const char* title) {
    d.fillRoundedRect(CX, CY, CW, CH, Color::Surface, Color::Background);
    d.drawText(TX, TY_TITLE, title, UI_FONT_TITLE, Color::Text, Color::Surface);
    d.fillRect(TX, TY_DIV, CW - 32, 1, Color::Track);
}

static constexpr int BODY_CLIP_X = CX + CW - 8;

static void clear_body(Display& d, int line, int rows = 1) {
    d.fillRect(TX, TY_BODY0 + line * TY_STEP - 13, BODY_CLIP_X - TX, TY_STEP * rows, Color::Surface);
}

static void body(Display& d, int line, const char* text, uint16_t color) {
    clear_body(d, line, 2);
    d.drawText(TX, TY_BODY0 + line * TY_STEP, text, UI_FONT_BODY, color, Color::Surface,
               BODY_CLIP_X);
}

static void body_kv(Display& d, int line, int col, const char* label, uint32_t val,
                    uint16_t vcol) {
    char buf[12];
    hex32(val, buf);
    const int x0 = TX + col * 148;
    const int y  = TY_BODY0 + line * TY_STEP;
    d.fillRect(x0, y - 13, 148, TY_STEP, Color::Surface);
    d.drawText(x0,      y, label, UI_FONT_BODY, Color::Secondary, Color::Surface);
    d.drawText(x0 + 72, y, buf,   UI_FONT_BODY, vcol,             Color::Surface);
}

static void draw_error_card(Display& d, const char* title,
                            const char* line1, const char* line2) {
    d.fillRoundedRect(CX, CY, CW, CH, Color::Surface, Color::Background);
    d.fillRoundedRect(TX, CY + 16, 28, 28, Color::Red, Color::Surface);
    d.drawText(TX + 10, CY + 36, "!", UI_FONT_TITLE, Color::Text, Color::Red);
    d.drawText(TX + 36, CY + 34, title, UI_FONT_TITLE, Color::Text, Color::Surface);
    d.fillRect(TX, CY + 52, CW - 32, 1, Color::Track);
    d.drawText(TX, CY + 72, line1, UI_FONT_BODY, Color::Secondary, Color::Surface, BODY_CLIP_X);
    d.drawText(TX, CY + 92, line2, UI_FONT_BODY, Color::Secondary, Color::Surface, BODY_CLIP_X);
}

struct WrpPrgResult {
    bool cr_unlocked, opt_unlocked, timeout, change_err;
    uint32_t optcr_val, optsr_val, flash_sr_val;
    uint32_t prg_after, cur_after, boot_after, boot_prg_after;
};

static WrpPrgResult program_recovery_options(uint32_t bootAddresses, uint32_t wpsnProgram) {
    WrpPrgResult res = {};

    *FLASH_CCR   = 0x0FFE0000u;
    *FLASH_OPTCCR = OPT_CLR_OPTCHANGEERR;
    __asm__ volatile ("dsb sy\nisb");

    if (*FLASH_CR & FLASH_CR_LOCK) {
        *FLASH_KEYR = FLASH_KEY1; __asm__ volatile ("dsb sy\nisb");
        *FLASH_KEYR = FLASH_KEY2; __asm__ volatile ("dsb sy\nisb");
    }
    res.cr_unlocked = ((*FLASH_CR & FLASH_CR_LOCK) == 0);
    if (!res.cr_unlocked) return res;

    if (*FLASH_OPTCR & OPT_LOCK) {
        *FLASH_OPTKEYR = OPTKEY1; __asm__ volatile ("dsb sy\nisb");
        *FLASH_OPTKEYR = OPTKEY2; __asm__ volatile ("dsb sy\nisb");
    }
    res.optcr_val   = *FLASH_OPTCR;
    res.opt_unlocked = ((res.optcr_val & OPT_LOCK) == 0);
    if (!res.opt_unlocked) { *FLASH_CR |= FLASH_CR_LOCK; return res; }

    *FLASH_WPSN_PRG = wpsnProgram;
    *FLASH_BOOT_PRG = bootAddresses;
    __asm__ volatile ("dsb sy\nisb");

    *FLASH_OPTCCR = OPT_CLR_OPTCHANGEERR;
    *FLASH_CCR    = 0x0FFE0000u;
    __asm__ volatile ("dsb sy\nisb");

    *FLASH_OPTCR |= OPT_START;
    __asm__ volatile ("dsb sy\nisb");

    uint32_t iters = 0;
    while ((*FLASH_OPTCR & OPT_START) && iters < 5000000u) { __asm__ volatile ("nop"); ++iters; }
    if (iters >= 5000000u) {
        res.timeout = true;
        *FLASH_OPTCR |= OPT_LOCK; *FLASH_CR |= FLASH_CR_LOCK;
        return res;
    }

    *FLASH_OPTCR |= OBL_LAUNCH;
    __asm__ volatile ("dsb sy\nisb");

    uint32_t oblIters = 0;
    while ((*FLASH_OPTCR & OBL_LAUNCH) && oblIters < 5000000u) { __asm__ volatile ("nop"); ++oblIters; }
    if (oblIters >= 5000000u) {
        res.timeout = true;
        *FLASH_OPTCR |= OPT_LOCK; *FLASH_CR |= FLASH_CR_LOCK;
        return res;
    }

    res.cur_after      = *FLASH_WPSN_CUR;
    res.optsr_val      = *FLASH_OPTSR_CUR;
    res.flash_sr_val   = *FLASH_SR;
    res.prg_after      = *FLASH_WPSN_PRG;
    res.boot_after     = *FLASH_BOOT_CUR;
    res.boot_prg_after = *FLASH_BOOT_PRG;

    if (res.optsr_val & OPT_CLR_OPTCHANGEERR) res.change_err = true;

    *FLASH_OPTCR |= OPT_LOCK;
    *FLASH_CR    |= FLASH_CR_LOCK;
    return res;
}

[[noreturn]] static void reboot_to_rom_dfu() {
    volatile uint32_t* const SCB_AIRCR = reinterpret_cast<volatile uint32_t*>(0xE000ED0Cu);
    __asm__ volatile ("cpsid i\ndsb sy");
    *SCB_AIRCR = 0x05FA0004u;
    __asm__ volatile ("dsb sy");
    while (true) { __asm__ volatile ("wfi"); }
}

static bool flash_unlock() {
    if ((*FLASH_CR & FLASH_CR_LOCK) == 0) return true;
    *FLASH_KEYR = FLASH_KEY1; __asm__ volatile ("dsb sy\nisb");
    *FLASH_KEYR = FLASH_KEY2; __asm__ volatile ("dsb sy\nisb");
    return ((*FLASH_CR & FLASH_CR_LOCK) == 0);
}

static void flash_lock() { *FLASH_CR |= FLASH_CR_LOCK; }

static void flash_clear_errors() {
    *FLASH_CCR = 0x0FFE0000u;
    __asm__ volatile ("dsb sy\nisb");
}

static uint32_t flash_wait_erase(uint32_t timeout_ms = 10000) {
    while ((*FLASH_SR & (FLASH_SR_BSY | FLASH_SR_QW)) && timeout_ms > 0) {
        delay_ms(1); --timeout_ms;
    }
    return *FLASH_SR;
}

static uint32_t flash_wait_busy() {
    int timeout = 5000000;
    while ((*FLASH_SR & (FLASH_SR_BSY | FLASH_SR_QW)) && --timeout > 0)
        __asm__ volatile ("nop");
    return *FLASH_SR;
}

static uint32_t flash_erase_sector(uint32_t sector) {
    flash_clear_errors();
    *FLASH_CR = FLASH_CR_SER | (sector << 8);
    __asm__ volatile ("dsb sy\nisb");
    *FLASH_CR |= FLASH_CR_START;
    __asm__ volatile ("dsb sy\nisb");
    uint32_t sr = flash_wait_erase(10000);
    *FLASH_CR &= ~FLASH_CR_SER;
    __asm__ volatile ("dsb sy\nisb");
    return sr;
}

static uint32_t flash_program_word256(uint32_t dest, const uint32_t* words8) {
    flash_clear_errors();
    *FLASH_CR |= FLASH_CR_PG;
    __asm__ volatile ("dsb sy\nisb");
    volatile uint32_t* pDest = reinterpret_cast<volatile uint32_t*>(dest);
    for (int i = 0; i < 8; ++i) pDest[i] = words8[i];
    __asm__ volatile ("dsb sy\nisb");
    flash_wait_busy();
    *FLASH_CR &= ~FLASH_CR_PG;
    __asm__ volatile ("dsb sy\nisb");
    return *FLASH_SR;
}

static bool arm_syscfg_boot(uint32_t bootHigh) {
    *RCC_APB4ENR |= RCC_SYSCFGEN;
    (void)*RCC_APB4ENR;
    const uint32_t ur2 = *SYSCFG_UR2;
    const uint32_t ur3 = *SYSCFG_UR3;
    *SYSCFG_UR2 = (ur2 & 0x0000FFFFu) | (bootHigh << 16);  // BOOT_ADD0 in [31:16]
    *SYSCFG_UR3 = (ur3 & 0xFFFF0000u) | bootHigh;          // BOOT_ADD1 in [15:0]
    __asm__ volatile ("dsb sy\nisb");
    return ((*SYSCFG_UR2 >> 16) == bootHigh) && ((*SYSCFG_UR3 & 0xFFFFu) == bootHigh);
}

[[noreturn]] static void warm_reset() {
    volatile uint32_t* const SCB_AIRCR = reinterpret_cast<volatile uint32_t*>(0xE000ED0Cu);
    __asm__ volatile ("cpsid i\ndsb sy");
    *SCB_AIRCR = (*SCB_AIRCR & 0x700u) | 0x05FA0004u;
    __asm__ volatile ("dsb sy");
    while (true) { __asm__ volatile ("wfi"); }
}

extern "C" int main() {
    debug_led(true, true, false);
    Display display;
    display.init();
    debug_led(false, true, false);
    display.clear(Color::Background);
    debug_led(false, false, true);

    draw_header(display);

    draw_card(display, "Arming ROM DFU fallback");

    uint32_t wpsnCur            = *FLASH_WPSN_CUR;
    uint32_t wpsnPrg            = *FLASH_WPSN_PRG;

    body_kv(display, 0, 0, "WRP0_CUR ", wpsnCur, (wpsnCur & 1u) ? Color::Green : Color::Red);
    body_kv(display, 0, 1, "WRP0_PRG ", wpsnPrg, (wpsnPrg & 1u) ? Color::Green : Color::Red);
    body(display, 1, "Setting boot addresses to STM32 system ROM...", Color::Secondary);

    uint32_t wpsnProgram = (wpsnCur & 1u) ? (wpsnCur & 0xFFu) : 0xFFu;
    WrpPrgResult prgRes  = program_recovery_options(ROM_BOOT_ADDRESSES, wpsnProgram);

    bool fallbackArmed =
        prgRes.cr_unlocked && prgRes.opt_unlocked && !prgRes.timeout &&
        !prgRes.change_err &&
        (prgRes.prg_after  & 0xFFu) == wpsnProgram &&
        (prgRes.cur_after  & 0xFFu) == wpsnProgram &&
        prgRes.boot_after     == ROM_BOOT_ADDRESSES &&
        prgRes.boot_prg_after == ROM_BOOT_ADDRESSES;

    if (!fallbackArmed) {
        draw_error_card(display, "ROM fallback failed",
                        "Cannot proceed without a confirmed safety net.",
                        "Connect USB. Use ST-Link or DFU to recover.");
        body_kv(display, 5, 0, "OPTCR", prgRes.optcr_val,   Color::Secondary);
        body_kv(display, 5, 1, "OPTSR", prgRes.optsr_val,   Color::Secondary);
        body_kv(display, 6, 0, "BOOT ", prgRes.boot_after,  Color::Secondary);
        body_kv(display, 6, 1, "SR   ", prgRes.flash_sr_val,Color::Secondary);
        while (true) { __asm__ volatile ("wfi"); }
    }

    body(display, 1, "ROM DFU armed for both BOOT pin states.    ", Color::Green);
    body_kv(display, 2, 0, "WRP_CUR  ", prgRes.cur_after,  Color::Green);
    body_kv(display, 2, 1, "BOOT_CUR ", prgRes.boot_after, Color::Green);
    body(display, 3, "Power loss now safely reboots to STM32 ROM.", Color::Secondary);
    body(display, 4, "Starting overwrite...",                       Color::Accent);
    delay_ms(500);

    draw_card(display, "Writing bootloader");
    body(display, 0, "ROM DFU fallback armed.", Color::Green);

    {
        uint32_t idleIters = 0;
        while ((*FLASH_SR & (FLASH_SR_BSY | FLASH_SR_QW)) && idleIters < 5000000u) {
            __asm__ volatile ("nop"); ++idleIters;
        }
        *FLASH_CCR   = 0x0FFE0000u;
        *FLASH_OPTCCR = OPT_CLR_OPTCHANGEERR;
        __asm__ volatile ("dsb sy\nisb");
    }

    if (!flash_unlock()) {
        draw_error_card(display, "Flash unlock failed",
                        "FLASH_CR lock bit did not clear.",
                        "Rebooting into ROM DFU...");
        delay_ms(500);
        reboot_to_rom_dfu();
    }

    constexpr uint32_t SECTOR_SIZE    = 128u * 1024u;
    constexpr uint32_t FLASH_BASE_ADDR = 0x08000000u;

    const uint8_t* p = boot_bin_start;
    const uint32_t numSegments = *reinterpret_cast<const uint32_t*>(p);
    p += 4;

    DfuSegment segments[16];
    for (uint32_t i = 0; i < numSegments && i < 16; ++i) {
        segments[i].address = *reinterpret_cast<const uint32_t*>(p); p += 4;
        segments[i].size    = *reinterpret_cast<const uint32_t*>(p); p += 4;
        segments[i].data    = p;
        p += (segments[i].size + 3u) & ~3u;
    }

    bool sectorNeeded[4] = {};
    for (uint32_t seg = 0; seg < numSegments; ++seg) {
        uint32_t segBase = segments[seg].address - FLASH_BASE_ADDR;
        for (uint32_t s = 0; s < 4; ++s) {
            uint32_t secStart = s * SECTOR_SIZE, secEnd = (s + 1) * SECTOR_SIZE;
            if (segBase + segments[seg].size <= secStart || segBase >= secEnd) continue;
            uint32_t lo = (segBase >= secStart) ? 0 : secStart - segBase;
            uint32_t hi = secEnd - segBase;
            if (hi > segments[seg].size) hi = segments[seg].size;
            for (uint32_t i = lo; i < hi; ++i) {
                if (segments[seg].data[i] != 0xFFu) { sectorNeeded[s] = true; break; }
            }
        }
    }

    for (uint32_t s = 0; s < 4; ++s) {
        if (!sectorNeeded[s]) continue;

        char msg[] = "Erasing sector 0...";
        msg[15] = static_cast<char>('0' + s);
        body(display, 1, msg, Color::Yellow);

        uint32_t eraseSr = flash_erase_sector(s);
        char buf[12];

        if (eraseSr & (FLASH_SR_BSY | FLASH_SR_QW)) {
            char failMsg[] = "Erase sector 0 : TIMEOUT";
            failMsg[13] = static_cast<char>('0' + s);
            flash_lock();
            draw_error_card(display, failMsg, "FLASH_SR:", "Rebooting into ROM DFU...");
            hex32(eraseSr, buf);
            display.drawText(TX + 80, CY + 72, buf, UI_FONT_BODY, Color::Red, Color::Surface);
            delay_ms(500);
            reboot_to_rom_dfu();
        } else if (eraseSr & FLASH_ERRORS) {
            char failMsg[] = "Erase sector 0 : ERROR";
            failMsg[13] = static_cast<char>('0' + s);
            flash_lock();
            draw_error_card(display, failMsg, "FLASH_SR:", "Rebooting into ROM DFU...");
            hex32(eraseSr, buf);
            display.drawText(TX + 80, CY + 72, buf, UI_FONT_BODY, Color::Red, Color::Surface);
            delay_ms(500);
            reboot_to_rom_dfu();
        }

        char okMsg[] = "Erased  sector 0.      ";
        okMsg[15] = static_cast<char>('0' + s);
        body(display, 1, okMsg, Color::Green);
    }

    body(display, 2, "Programming...", Color::Yellow);

    const int barX = TX, barY = TY_BODY0 + 3 * TY_STEP - 4;
    const int barW = CW - 32, barH = 12;
    display.drawRect(barX, barY, barW, barH, Color::Track);

    uint32_t nonBlankBlocks = 0;
    for (uint32_t seg = 0; seg < numSegments; ++seg) {
        for (uint32_t offset = 0; offset < segments[seg].size; offset += 32) {
            for (uint32_t b = 0; b < 32 && (offset + b) < segments[seg].size; ++b) {
                if (segments[seg].data[offset + b] != 0xFFu) { ++nonBlankBlocks; break; }
            }
        }
    }

    uint32_t writeSr = 0;
    bool writeFailed = false;
    uint32_t failedAddr = 0;
    int lastFillW = -1;
    uint32_t blocksWritten = 0;

    for (uint32_t seg = 0; seg < numSegments && !writeFailed; ++seg) {
        const uint32_t segSize = segments[seg].size;
        const uint32_t segAddr = segments[seg].address;
        const uint8_t* segData = segments[seg].data;

        for (uint32_t offset = 0; offset < segSize; offset += 32) {
            uint32_t blockWords[8];
            bool blockHasData = false;
            for (int w = 0; w < 8; ++w) {
                uint32_t wordOffset = offset + static_cast<uint32_t>(w) * 4;
                if (wordOffset + 4 <= segSize) {
                    blockWords[w] = *reinterpret_cast<const uint32_t*>(segData + wordOffset);
                } else if (wordOffset < segSize) {
                    uint32_t val = 0xFFFFFFFFu;
                    uint8_t* pv  = reinterpret_cast<uint8_t*>(&val);
                    for (uint32_t b = 0; b < segSize - wordOffset; ++b)
                        pv[b] = segData[wordOffset + b];
                    blockWords[w] = val;
                } else {
                    blockWords[w] = 0xFFFFFFFFu;
                }
                if (blockWords[w] != 0xFFFFFFFFu) blockHasData = true;
            }

            if (!blockHasData) continue;

            writeSr = flash_program_word256(segAddr + offset, blockWords);
            if (writeSr & FLASH_ERRORS) {
                writeFailed = true;
                failedAddr  = segAddr + offset;
                break;
            }

            ++blocksWritten;
            if (nonBlankBlocks > 0) {
                int fillW = static_cast<int>((blocksWritten * static_cast<uint32_t>(barW - 2))
                                             / nonBlankBlocks);
                if (fillW < 1) fillW = 1;
                if (fillW != lastFillW) {
                    display.fillRect(barX + 1, barY + 1, fillW, barH - 2, Color::Yellow);
                    lastFillW = fillW;
                }
            }
        }
    }

    if (writeFailed) {
        display.fillRect(barX + 1, barY + 1, barW - 2, barH - 2, Color::Red);
        char buf[12];
        hex32(failedAddr, buf);
        body(display, 2, "Program : FAILED", Color::Red);
        body_kv(display, 3, 0, "Addr ", failedAddr, Color::Red);
        flash_lock();
        body(display, 4, "Rebooting into ROM DFU...", Color::Yellow);
        delay_ms(500);
        reboot_to_rom_dfu();
    }

    display.fillRect(barX + 1, barY + 1, barW - 2, barH - 2, Color::Green);
    body(display, 2, "Program  : OK           ", Color::Green);

    body(display, 4, "Verifying...", Color::Yellow);

    bool verifyOk = true;
    uint32_t mismatchAddr = 0;

    for (uint32_t seg = 0; seg < numSegments && verifyOk; ++seg) {
        const uint8_t* pFlash = reinterpret_cast<const uint8_t*>(segments[seg].address);
        for (uint32_t i = 0; i < segments[seg].size; ++i) {
            uint32_t s = (segments[seg].address - FLASH_BASE_ADDR + i) / SECTOR_SIZE;
            if (s < 4 && !sectorNeeded[s]) continue;
            if (pFlash[i] != segments[seg].data[i]) {
                verifyOk     = false;
                mismatchAddr = segments[seg].address + i;
                break;
            }
        }
    }

    flash_lock();

    if (!verifyOk) {
        body_kv(display, 4, 0, "Mismatch ", mismatchAddr, Color::Red);
        body(display, 5, "Rebooting into ROM DFU...", Color::Yellow);
        delay_ms(500);
        reboot_to_rom_dfu();
    }

    body(display, 4, "Verify   : 100% MATCH   ", Color::Green);
    body(display, 5, "Handing off to new bootloader...", Color::Secondary);

    if (arm_syscfg_boot(FLASH_BOOT_ADDRESS)) {
        body(display, 6, "Done. Resetting into new bootloader...", Color::Accent);
        delay_ms(1000);
        warm_reset();
    }

    body(display, 6, "SYSCFG override failed; committing option byte...", Color::Yellow);

    {
        *FLASH_CCR    = 0x0FFE0000u;
        *FLASH_OPTCCR = OPT_CLR_OPTCHANGEERR;
        __asm__ volatile ("dsb sy\nisb");

        if (*FLASH_CR   & FLASH_CR_LOCK) {
            *FLASH_KEYR = FLASH_KEY1; __asm__ volatile ("dsb sy\nisb");
            *FLASH_KEYR = FLASH_KEY2; __asm__ volatile ("dsb sy\nisb");
        }
        if (*FLASH_OPTCR & OPT_LOCK) {
            *FLASH_OPTKEYR = OPTKEY1; __asm__ volatile ("dsb sy\nisb");
            *FLASH_OPTKEYR = OPTKEY2; __asm__ volatile ("dsb sy\nisb");
        }

        *FLASH_WPSN_PRG = wpsnProgram;
        *FLASH_BOOT_PRG = (ROM_BOOT_ADDRESS << 16) | FLASH_BOOT_ADDRESS;
        __asm__ volatile ("dsb sy\nisb");

        *FLASH_OPTCCR = OPT_CLR_OPTCHANGEERR;
        *FLASH_CCR    = 0x0FFE0000u;
        __asm__ volatile ("dsb sy\nisb");

        *FLASH_OPTCR |= OPT_START;
        __asm__ volatile ("dsb sy\nisb");

        uint32_t iters = 0;
        while ((*FLASH_OPTCR & OPT_START) && iters < 5000000u) {
            __asm__ volatile ("nop"); ++iters;
        }

        *FLASH_OPTCR |= OBL_LAUNCH;
        __asm__ volatile ("dsb sy\nisb");
        uint32_t oblIters = 0;
        while ((*FLASH_OPTCR & OBL_LAUNCH) && oblIters < 5000000u) {
            __asm__ volatile ("nop"); ++oblIters;
        }

        *FLASH_OPTCR |= OPT_LOCK;
        *FLASH_CR    |= FLASH_CR_LOCK;
    }

    delay_ms(1000);
    warm_reset();

    return 0;
}
