# Bootloader Overwrite & Flash Diagnostic Utility

A bare-metal C++ firmware application that builds images for both **Slot A** (`0x90000000`) and **Slot B** (`0x90400000`), intended to be launched via the [web flasher](../README.md).

It disables the internal flash write-protection status (WRP) and overwrites internal flash Sector 0 (`0x08000000`) with a replacement bootloader binary.

>[!CAUTION]
>**HIGH BRICK RISK:**
>Overwriting internal flash (`0x08000000`) is an advanced research and recovery procedure.
>Before erasing, the utility sets and verifies both boot addresses to STM32 system memory. If erase, programming,
>or readback verification fails, it leaves that recovery setting in place and requests a warm reset into the STM32 ROM
>bootloader. With USB connected, the ROM bootloader provides DFU while the calculator remains powered on.
>If the fallback option bytes cannot be programmed, power is lost during option-byte programming, or ROM DFU is unavailable,
>recovery may still require an external ST-Link/SWD programmer.
>
>Do **NOT** run this utility unless you have decent soldering skills, an ST-Link programmer (or any other compatible SWD debugger), and a backup of your original bootloader binary.
>
>Did something still go wrong? Join our [Discord server](https://discord.gg/D8dKsYvVSR) and we'll help you recover.

---

## What It Does

When booted with full privileges:

1. **Initializes the Display:** Takes control of the display controller (ST7789V) and renders an on-device diagnostic interface.
2. **Checks Flash Protection:** Unlocks the STM32H7 Flash control registers (`0x52002000`) using standard keys and queries `FLASH_WPSN_CUR` for write-protection status.
3. **Arms ROM Recovery:** Sets both boot addresses to the STM32 system ROM and verifies the option-byte readback before any internal flash erase. This makes the ROM bootloader the reset target for either BOOT pin state until the rewrite is verified.
4. **Erases and Programs:** Disables write protection when needed, erases the required 128 KiB sectors in Bank 1, and writes the embedded replacement bootloader.
5. **Readback Verification:** Compares the written internal flash memory against the image byte-for-byte. On a mismatch, it keeps the ROM boot setting and warm-resets into DFU. On a full match, it restores the boot addresses saved at startup.

---

## Prerequisites

* **LLVM/Clang Toolchain:** `clang`, `clang++`, `lld`, and `llvm-objcopy` with ARM cross-compilation support (`-target arm-none-eabi`).
* **`dfu-util`:** Installed on your host machine.
* **`python3`:** Used by the build to extract the bootloader binary from the DFU container.
* **WireHax:** Compiled in release mode (`cargo build --release` in the project root).
* **Target Bootloader DFU:** You must supply your own bootloader DFU file (e.g. dumped from your calculator, an extracted stock bootloader, or a custom bootloader like LibreCalc). NumCrack does not distribute proprietary NumWorks binaries.

---

## Build, Flash, and Run

### 1. Provide the Target Bootloader

Place your replacement bootloader DFU inside this directory:

```sh
cp path/to/your/bootloader.dfu bootloader.dfu
```

The build extracts the raw binary from the DFU container automatically via `scripts/extract_dfu.py`.

### 2. Compile the Slot A and Slot B Binaries

From this directory (`overwrite_bootloader`):

```sh
make BOOT_DFU=bootloader.dfu
```

This compiles the bare-metal C++ code and links two raw images:

| Target | Output |
|--------|--------|
| `make slot_a` | `../docs/.vitepress/theme/assets/slot_a.bin` |
| `make slot_b` | `../docs/.vitepress/theme/assets/slot_b.bin` |

Running `make` (or `make all`) builds both.

### 3. Flash the slots

You can use the [web flasher](../README.md) to flash these images after you built them.
