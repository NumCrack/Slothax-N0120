CXX = clang++
CC = clang
OBJCOPY = llvm-objcopy
DFU_UTIL = dfu-util

SRC_DIR   = src
INC_DIR   = include
BUILD_DIR ?= build
EXPORT_DIR ?= ../docs/.vitepress/theme/assets
BOOT_DFU ?= librecalc-bootloader.dfu
BOOT_BIN  = $(BUILD_DIR)/bootloader.bin

ifeq ($(filter clean,$(MAKECMDGOALS)),)
  ifeq ($(wildcard $(BOOT_DFU)),)
    $(error Target bootloader DFU not found at '$(BOOT_DFU)'. Please dump your bootloader or specify: make BOOT_DFU=/path/to/bootloader.dfu)
  endif
endif

SLOT_A_ELF = $(BUILD_DIR)/slot_a.elf
SLOT_B_ELF = $(BUILD_DIR)/slot_b.elf
SLOT_A_BIN = $(EXPORT_DIR)/slot_a.bin
SLOT_B_BIN = $(EXPORT_DIR)/slot_b.bin
SLOT_B_LD  = $(BUILD_DIR)/linker_slot_b.ld

SRCS_CPP = startup.cpp display.cpp main.cpp
OBJS_CPP = $(patsubst %.cpp,$(BUILD_DIR)/%.o,$(SRCS_CPP))
ASM_CPP  = $(patsubst %.cpp,$(BUILD_DIR)/%.s,$(SRCS_CPP))

BOOT_ASM = $(BUILD_DIR)/boot_image.s
BOOT_OBJ = $(BUILD_DIR)/boot_image.o

KERNEL_OBJ = $(BUILD_DIR)/kernel_sled.o

OBJS = $(OBJS_CPP) $(BOOT_OBJ) $(KERNEL_OBJ)
ASMS = $(ASM_CPP) $(BOOT_ASM)

CXXFLAGS = -target arm-none-eabi \
           -mcpu=cortex-m7 \
           -mthumb \
           -mfloat-abi=soft \
           -O2 \
           -std=c++17 \
           -ffreestanding \
           -fno-exceptions \
           -fno-rtti \
           -fno-unwind-tables \
           -Wall \
           -Wextra \
           -I $(INC_DIR)

ASFLAGS = -target arm-none-eabi \
          -mcpu=cortex-m7 \
          -mthumb \
          -I $(BUILD_DIR) \
          -I $(INC_DIR)

LDFLAGS = -fuse-ld=lld \
          -nostdlib \
          -Wl,--gc-sections

.PHONY: all clean flash boot check slot_a slot_b

.SECONDARY:

all: $(SLOT_A_BIN) $(SLOT_B_BIN)

slot_a: $(SLOT_A_BIN)
slot_b: $(SLOT_B_BIN)

$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

$(BUILD_DIR)/%.s: $(SRC_DIR)/%.cpp | $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) -S $< -o $@

$(BUILD_DIR)/%.o: $(BUILD_DIR)/%.s | $(BUILD_DIR)
	$(CC) $(ASFLAGS) -c $< -o $@

$(BOOT_BIN): $(BOOT_DFU) | $(BUILD_DIR)
	python3 scripts/extract_dfu.py $(BOOT_DFU) $(BOOT_BIN)

$(BOOT_ASM): $(BOOT_BIN) | $(BUILD_DIR)
	@echo '.syntax unified' > $@
	@echo '.section .rodata' >> $@
	@echo '.global boot_bin_start, boot_bin_end' >> $@
	@echo '.align 4' >> $@
	@echo 'boot_bin_start:' >> $@
	@echo '.incbin "$(notdir $(BOOT_BIN))"' >> $@
	@echo 'boot_bin_end:' >> $@

$(BOOT_OBJ): $(BOOT_ASM) | $(BUILD_DIR)
	$(CC) $(ASFLAGS) -c $< -o $@

$(KERNEL_OBJ): $(SRC_DIR)/kernel_sled.S | $(BUILD_DIR)
	$(CC) $(ASFLAGS) -c $< -o $@

$(SLOT_B_LD): linker.ld | $(BUILD_DIR)
	sed 's/0x90000000/0x90400000/g' $< > $@

$(SLOT_A_ELF): $(OBJS) linker.ld | $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) $(LDFLAGS) -T linker.ld $(OBJS) -o $@

$(SLOT_B_ELF): $(OBJS) $(SLOT_B_LD) | $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) $(LDFLAGS) -T $(SLOT_B_LD) $(OBJS) -o $@

$(SLOT_A_BIN): $(SLOT_A_ELF)
	$(OBJCOPY) -O binary $< $@
	@echo "Built $@ (size: $$(stat -c %s $@) bytes)"

$(SLOT_B_BIN): $(SLOT_B_ELF)
	$(OBJCOPY) -O binary $< $@
	@echo "Built $@ (size: $$(stat -c %s $@) bytes)"

clean:
	rm -rf $(BUILD_DIR)
