# =============================================================================
# Makefile — STM32F407 Secure Bootloader
# =============================================================================
#
# Toolchain: arm-none-eabi-gcc (Cortex-M4, Thumb-2, hard-float ABI)
# QEMU:      qemu-system-arm  -machine netduinoplus2
#
# Targets:
#   make              build bootloader ELF + BIN + HEX
#   make test_app     build the hello-world test application
#   make sign         HMAC-SHA256 sign the test application
#   make flash_image  combine bootloader + signed app into 1 MB flash.bin
#   make qemu         run bootloader in QEMU  (Ctrl-A X to quit)
#   make qemu_gdb     start QEMU with GDB stub on :1234
#   make qemu_trace   dump CPU instruction trace to /tmp/qemu_trace.txt
#   make clean        remove build outputs
# =============================================================================

# ---------------------------------------------------------------------------
# Toolchain
# ---------------------------------------------------------------------------
CROSS   := arm-none-eabi-
CC      := $(CROSS)gcc
AS      := $(CROSS)gcc
LD      := $(CROSS)gcc
OBJCOPY := $(CROSS)objcopy
OBJDUMP := $(CROSS)objdump
SIZE    := $(CROSS)size
PYTHON  := python3

# ---------------------------------------------------------------------------
# Directories
# ---------------------------------------------------------------------------
SRC_DIR    := src
INC_DIR    := include
BUILD_DIR  := build
TEST_DIR   := test/hello_app
TEST_BUILD := build/test_app
TOOLS_DIR  := tools

# ---------------------------------------------------------------------------
# Bootloader sources
# ---------------------------------------------------------------------------
C_SOURCES   := $(SRC_DIR)/bootloader.c \
               $(SRC_DIR)/uart.c       \
               $(SRC_DIR)/crypto.c     \
               $(SRC_DIR)/flash.c

ASM_SOURCES := $(SRC_DIR)/startup.s

C_OBJS   := $(patsubst $(SRC_DIR)/%.c, $(BUILD_DIR)/%.o, $(C_SOURCES))
ASM_OBJS := $(patsubst $(SRC_DIR)/%.s, $(BUILD_DIR)/%.o, $(ASM_SOURCES))
OBJS     := $(ASM_OBJS) $(C_OBJS)

# ---------------------------------------------------------------------------
# Compiler / linker flags
# ---------------------------------------------------------------------------
ARCH_FLAGS := -mcpu=cortex-m4 -mthumb -mfpu=fpv4-sp-d16 -mfloat-abi=hard

CFLAGS  := $(ARCH_FLAGS)          \
            -std=c99               \
            -ffreestanding         \
            -fno-builtin           \
            -fno-stack-protector   \
            -Wall -Wextra -Werror  \
            -Wno-unused-parameter  \
            -Os -g3                \
            -I$(INC_DIR)

ASFLAGS := $(ARCH_FLAGS) -g3

LDFLAGS := $(ARCH_FLAGS)            \
            -T linker.ld             \
            -nostdlib                \
            -Wl,--gc-sections        \
            -Wl,-Map=$(BUILD_DIR)/bootloader.map \
            -Wl,--print-memory-usage

# ---------------------------------------------------------------------------
# Output files
# ---------------------------------------------------------------------------
TARGET_ELF := $(BUILD_DIR)/bootloader.elf
TARGET_BIN := $(BUILD_DIR)/bootloader.bin
TARGET_HEX := $(BUILD_DIR)/bootloader.hex
TARGET_LST := $(BUILD_DIR)/bootloader.lst

# ---------------------------------------------------------------------------
# Test application
# ---------------------------------------------------------------------------
TEST_ELF    := $(TEST_BUILD)/hello_app.elf
TEST_BIN    := $(TEST_BUILD)/hello_app.bin
TEST_SIGNED := $(TEST_BUILD)/hello_app_signed.bin

# ---------------------------------------------------------------------------
# QEMU
# USART1 (PA9=TX PA10=RX AF7) is mapped to serial0 in netduinoplus2.
# ---------------------------------------------------------------------------
QEMU         := qemu-system-arm
QEMU_MACHINE := netduinoplus2
QEMU_FLAGS   := -machine $(QEMU_MACHINE) \
                -nographic               \
                -monitor none            \
                -serial stdio            \
                -kernel $(TARGET_ELF)

# ---------------------------------------------------------------------------
# Default target
# ---------------------------------------------------------------------------
.PHONY: all
all: $(TARGET_BIN) $(TARGET_HEX) $(TARGET_LST)
	@echo ""
	@$(SIZE) $(TARGET_ELF)
	@echo ""
	@echo "  ELF: $(TARGET_ELF)"
	@echo "  BIN: $(TARGET_BIN)"
	@echo "  HEX: $(TARGET_HEX)"

# ---------------------------------------------------------------------------
# Compile C sources
# ---------------------------------------------------------------------------
$(BUILD_DIR)/%.o: $(SRC_DIR)/%.c | $(BUILD_DIR)
	@echo "  CC  $<"
	$(CC) $(CFLAGS) -c $< -o $@

# ---------------------------------------------------------------------------
# Assemble .s sources
# ---------------------------------------------------------------------------
$(BUILD_DIR)/%.o: $(SRC_DIR)/%.s | $(BUILD_DIR)
	@echo "  AS  $<"
	$(AS) $(ASFLAGS) -c $< -o $@

# ---------------------------------------------------------------------------
# Link
# ---------------------------------------------------------------------------
$(TARGET_ELF): $(OBJS)
	@echo "  LD  $@"
	$(LD) $(LDFLAGS) $(OBJS) -o $@

# ---------------------------------------------------------------------------
# Post-process
# ---------------------------------------------------------------------------
$(TARGET_BIN): $(TARGET_ELF)
	$(OBJCOPY) -O binary $< $@

$(TARGET_HEX): $(TARGET_ELF)
	$(OBJCOPY) -O ihex $< $@

$(TARGET_LST): $(TARGET_ELF)
	$(OBJDUMP) -d -S $< > $@

# ---------------------------------------------------------------------------
# Test application
# ---------------------------------------------------------------------------
.PHONY: test_app
test_app: $(TEST_ELF) $(TEST_BIN)
	@$(SIZE) $(TEST_ELF)
	@echo "  BIN: $(TEST_BIN)"

$(TEST_BUILD)/hello_startup.o: $(TEST_DIR)/hello_startup.s | $(TEST_BUILD)
	@echo "  AS  $<"
	$(AS) $(ASFLAGS) -c $< -o $@

$(TEST_BUILD)/hello_main.o: $(TEST_DIR)/hello_main.c | $(TEST_BUILD)
	@echo "  CC  $<"
	$(CC) $(CFLAGS) -c $< -o $@

$(TEST_ELF): $(TEST_BUILD)/hello_startup.o $(TEST_BUILD)/hello_main.o
	@echo "  LD  $@"
	$(LD) $(ARCH_FLAGS) -T $(TEST_DIR)/hello_app.ld -nostdlib \
	      -Wl,--gc-sections -Wl,-Map=$(TEST_BUILD)/hello_app.map \
	      $^ -o $@

$(TEST_BIN): $(TEST_ELF)
	$(OBJCOPY) -O binary $< $@

# ---------------------------------------------------------------------------
# Sign
# ---------------------------------------------------------------------------
.PHONY: sign
sign: $(TEST_BIN)
	@echo "  SIGN $<"
	$(PYTHON) $(TOOLS_DIR)/sign_image.py \
	    --input  $(TEST_BIN)    \
	    --output $(TEST_SIGNED) \
	    --version 1
	@echo "  OUT: $(TEST_SIGNED)"

# ---------------------------------------------------------------------------
# Combined flash image  (bootloader @ offset 0, signed app @ 64 KB)
# ---------------------------------------------------------------------------
FLASH_IMAGE := $(BUILD_DIR)/flash.bin

.PHONY: flash_image
flash_image: all sign
	@echo "  IMG $(FLASH_IMAGE)"
	dd if=/dev/zero bs=1M count=1 2>/dev/null | tr '\0' '\377' > $(FLASH_IMAGE)
	dd if=$(TARGET_BIN)  of=$(FLASH_IMAGE) bs=1 conv=notrunc 2>/dev/null
	dd if=$(TEST_SIGNED) of=$(FLASH_IMAGE) bs=1 seek=65536 conv=notrunc 2>/dev/null
	@echo "  $(FLASH_IMAGE) ready"

# ---------------------------------------------------------------------------
# QEMU targets
# ---------------------------------------------------------------------------
.PHONY: qemu
qemu: $(TARGET_ELF)
	$(QEMU) $(QEMU_FLAGS)

.PHONY: qemu_gdb
qemu_gdb: $(TARGET_ELF)
	@echo "GDB stub on :1234"
	@echo "  arm-none-eabi-gdb $(TARGET_ELF)"
	@echo "  (gdb) target remote :1234"
	$(QEMU) $(QEMU_FLAGS) -S -gdb tcp::1234

.PHONY: qemu_trace
qemu_trace: $(TARGET_ELF)
	@echo "CPU trace → /tmp/qemu_trace.txt"
	$(QEMU) -machine $(QEMU_MACHINE) -nographic -monitor none \
	        -serial /dev/null -kernel $(TARGET_ELF) \
	        -d in_asm -D /tmp/qemu_trace.txt &
	sleep 3 && kill %% 2>/dev/null || true
	head -30 /tmp/qemu_trace.txt

# ---------------------------------------------------------------------------
# Utilities
# ---------------------------------------------------------------------------
.PHONY: disasm
disasm: $(TARGET_ELF)
	$(OBJDUMP) -d -S $< | less

.PHONY: size
size: $(TARGET_ELF)
	$(SIZE) -A $<

# ---------------------------------------------------------------------------
# Directories
# ---------------------------------------------------------------------------
$(BUILD_DIR):
	mkdir -p $@

$(TEST_BUILD):
	mkdir -p $@

# ---------------------------------------------------------------------------
# Clean
# ---------------------------------------------------------------------------
.PHONY: clean
clean:
	rm -rf $(BUILD_DIR)

# ---------------------------------------------------------------------------
# Help
# ---------------------------------------------------------------------------
.PHONY: help
help:
	@echo "Targets:"
	@echo "  all          build bootloader (default)"
	@echo "  test_app     build hello-world test app"
	@echo "  sign         HMAC-SHA256 sign the test app"
	@echo "  flash_image  combined 1 MB bootloader+app flash image"
	@echo "  qemu         run in QEMU  (Ctrl-A X to quit)"
	@echo "  qemu_gdb     QEMU with GDB stub on :1234"
	@echo "  qemu_trace   CPU instruction trace to /tmp/qemu_trace.txt"
	@echo "  disasm       annotated disassembly (pager)"
	@echo "  size         section sizes"
	@echo "  clean        remove build outputs"
