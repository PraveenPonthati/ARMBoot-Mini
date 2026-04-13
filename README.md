# STM32F407 Secure Bootloader

A bare-metal secure bootloader for the **ARM Cortex-M4 (STM32F407)**, written entirely in **C99 and Thumb-2 assembly** with zero dependencies — no libc, no RTOS, no vendor HAL.

Verifies firmware authenticity using **HMAC-SHA256** before every boot. Supports UART-based firmware updates. Fully testable in **QEMU** with no hardware required.

---

## Features

- **Cryptographic boot verification** — HMAC-SHA256 + CRC-32 over every firmware image before execution
- **Tamper detection** — any modified byte in the firmware binary is detected and rejected
- **UART firmware update** — receive a new signed image over serial (USART1) without a debugger
- **Python signing tool** — signs raw `.bin` files with HMAC-SHA256; stdlib only, no pip dependencies
- **Freestanding C99** — no libc, no vendor SDK, no HAL; every peripheral driven by direct register writes
- **QEMU verified** — full boot chain confirmed under `qemu-system-arm -machine netduinoplus2`

---

## How It Works

```
Power on
   │
   ▼
startup.s ── sets MSP, copies .data, zeros .bss
   │
   ▼
bootloader_main()
   │
   ├─ uart_init()          USART1 @ 115200 baud (PA9=TX, PA10=RX, AF7, APB2)
   │
   ├─ 3-second window ─── if 'U' received → enter firmware update mode
   │                             │
   │                             ├─ receive signed image over UART
   │                             ├─ verify HMAC-SHA256 in RAM
   │                             ├─ erase flash sectors 4-11
   │                             └─ write image to 0x08010000
   │
   ├─ bl_verify_app()
   │       ├─ check magic  0xB007AB1E
   │       ├─ check length
   │       ├─ CRC-32 over raw image
   │       └─ HMAC-SHA256(key, header ∥ image) == stored tag
   │
   └─ bl_jump_to_app()     load app SP + PC, set VTOR, branch
          │
          ▼
     Application runs at 0x08010000
```

---

## Signed Image Layout

Every firmware image is wrapped by `sign_image.py` before flashing:

```
Offset    Size    Field
──────────────────────────────────────────────
0         4       Magic  0xB007AB1E (LE)
4         4       Version (LE)
8         4       Image length in bytes (LE)
12        4       CRC-32 over raw image (LE)
16        N       Raw binary image
16+N      32      HMAC-SHA256(key, header ∥ image)
```

---

## Memory Map

```
0x08000000 ── 0x0800FFFF   Bootloader   (64 KB, sectors 0-3)
0x08010000 ── 0x080FFFFF   Application  (960 KB, sectors 4-11)
0x20000000 ── 0x2001FFFF   SRAM         (128 KB)
```

---

## Project Structure

```
stm32_bootloader/
├── Makefile
├── linker.ld                    # hand-written linker script
├── include/
│   ├── bootloader.h
│   ├── uart.h
│   ├── crypto.h
│   └── flash.h
├── src/
│   ├── startup.s                # ARM reset handler (Thumb-2 ASM)
│   ├── bootloader.c             # secure boot verify + UART update logic
│   ├── uart.c                   # polling USART1 driver (bare registers)
│   ├── crypto.c                 # SHA-256, HMAC-SHA256, CRC-32 (pure C)
│   └── flash.c                  # STM32F4 flash erase/write
├── tools/
│   └── sign_image.py            # firmware signing + verification tool
└── test/
    └── hello_app/
        ├── hello_startup.s
        ├── hello_main.c
        └── hello_app.ld
```

---

## Requirements

| Tool | Version | Install |
|---|---|---|
| arm-none-eabi-gcc | any recent | `sudo apt install gcc-arm-none-eabi` |
| qemu-system-arm | ≥ 6.x | `sudo apt install qemu-system-arm` |
| Python 3 | ≥ 3.8 | `sudo apt install python3` |

**macOS:** `brew install --cask gcc-arm-embedded && brew install qemu`

---

## Build & Run

```bash
# Build the bootloader
make

# Build and sign the test application
make test_app
make sign

# Run bootloader only (no app — boots then halts safely)
make qemu

# Full verified boot chain in QEMU
qemu-system-arm \
  -machine netduinoplus2 \
  -nographic \
  -monitor none \
  -serial stdio \
  -kernel build/bootloader.elf \
  -device loader,file=build/test_app/hello_app_signed.bin,addr=0x08010000,force-raw=on
```

Press **Ctrl-A then X** to quit QEMU.

---

## Expected QEMU Output

```
===========================================
 Secure Bootloader v1.0 — STM32F407
 Built: Jan  1 1980 00:00:00
===========================================
[BL] UART initialised at 115200 baud
[BL] Press 'U' within 3 seconds for firmware update...
[BL] Verifying application image...
[BL] Image version: 0x00000001, length: 0x00000690 bytes
[BL] CRC-32 OK
[BL] HMAC-SHA256 OK — image authentic
[BL] Jumping to application at 0x08010010
```

---

## Tamper Detection Demo

Flip any byte in the signed binary — the bootloader catches it before execution:

```bash
python3 -c "
d = bytearray(open('build/test_app/hello_app_signed.bin','rb').read())
d[50] ^= 0xFF
open('/tmp/tampered.bin','wb').write(d)
"

qemu-system-arm -machine netduinoplus2 -nographic -monitor none \
  -serial stdio -kernel build/bootloader.elf \
  -device loader,file=/tmp/tampered.bin,addr=0x08010000,force-raw=on
```

Output:
```
[BL] ERROR: CRC-32 mismatch. Got 0xC2835D8F, expected 0x5E26D114
[BL] SECURE BOOT FAILED — halting.
[BL] Send 'U' and reset to enter update mode.
```

---

## Signing Your Own Firmware

```bash
# Sign a raw binary
python3 tools/sign_image.py --input your_app.bin --output your_app_signed.bin --version 2

# Verify an existing signed image
python3 tools/sign_image.py --verify --input your_app_signed.bin
```

The HMAC key is defined in `src/bootloader.c` (`BL_HMAC_KEY`) and must match the key used in `sign_image.py` (`DEFAULT_KEY`). Replace both with your own secret key before production use.

---

## Build Size

```
FLASH:  5,796 bytes  (8.84% of 64 KB bootloader region)
SRAM:  67,632 bytes  (51.6% of 128 KB — includes 64 KB firmware receive buffer)
```

---

## Make Targets

| Target | Description |
|---|---|
| `make` | Build bootloader ELF, BIN, HEX |
| `make test_app` | Build hello-world test application |
| `make sign` | HMAC-SHA256 sign the test application |
| `make flash_image` | Combine bootloader + signed app into 1 MB `flash.bin` |
| `make qemu` | Run bootloader in QEMU |
| `make qemu_gdb` | QEMU with GDB stub on port 1234 |
| `make qemu_trace` | Dump CPU instruction trace to `/tmp/qemu_trace.txt` |
| `make clean` | Remove all build outputs |
