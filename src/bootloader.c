/*
 * bootloader.c — Main bootloader logic
 *
 * Secure boot flow:
 *   1. UART early initialisation
 *   2. Print banner
 *   3. Check for update request (host sends 'U' within 3 seconds)
 *   4a. If update requested: enter firmware update mode
 *   4b. Otherwise: verify HMAC-SHA256 of app image
 *   5. If HMAC valid: jump to application
 *   6. If HMAC invalid: halt (never jump to untrusted code)
 *
 * No standard library — freestanding C99.
 */

#include "bootloader.h"
#include "uart.h"
#include "crypto.h"
#include "flash.h"

/* -----------------------------------------------------------------------
 * HMAC key — MUST match the key used in tools/sign_image.py
 * In production: derive from device-unique OTP / eFuse memory.
 * ----------------------------------------------------------------------- */
const uint8_t BL_HMAC_KEY[32] = {
    0xDE, 0xAD, 0xBE, 0xEF, 0xCA, 0xFE, 0xBA, 0xBE,
    0x01, 0x23, 0x45, 0x67, 0x89, 0xAB, 0xCD, 0xEF,
    0xFE, 0xDC, 0xBA, 0x98, 0x76, 0x54, 0x32, 0x10,
    0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88,
};

/* -----------------------------------------------------------------------
 * SCB registers for vector table relocation and system reset
 * ----------------------------------------------------------------------- */
#define SCB_BASE        0xE000ED00U
#define SCB_VTOR        (*(volatile uint32_t *)(SCB_BASE + 0x08U))
#define SCB_AIRCR       (*(volatile uint32_t *)(SCB_BASE + 0x0CU))

#define SCB_AIRCR_VECTKEY    (0x05FAU << 16)
#define SCB_AIRCR_SYSRESETREQ (1U << 2)

/* -----------------------------------------------------------------------
 * SysTick for crude delay (used in update timeout)
 * ----------------------------------------------------------------------- */
#define SYSTICK_BASE    0xE000E010U
#define SYSTICK_CTRL    (*(volatile uint32_t *)(SYSTICK_BASE + 0x00U))
#define SYSTICK_LOAD    (*(volatile uint32_t *)(SYSTICK_BASE + 0x04U))
#define SYSTICK_VAL     (*(volatile uint32_t *)(SYSTICK_BASE + 0x08U))

#define SYSTICK_CTRL_ENABLE    (1U << 0)
#define SYSTICK_CTRL_CLKSRC    (1U << 2)   /* use processor clock */
#define SYSTICK_CTRL_COUNTFLAG (1U << 16)

/* HSI clock = 16 MHz; reload for 1ms = 16000 - 1 */
#define SYSTICK_1MS_RELOAD  (16000U - 1U)

/* -----------------------------------------------------------------------
 * Firmware update protocol constants
 * ----------------------------------------------------------------------- */
#define FWUP_MAGIC       0x46575550U   /* 'FWUP' */
#define CHUNK_SIZE       128U
#define ACK              0x06U
#define NAK              0x15U
#define MAX_RETRIES      3U
#define UPDATE_TIMEOUT_MS 3000U        /* wait 3s for 'U' at startup */

/* Maximum image size (app region - header - HMAC tag) */
#define MAX_IMAGE_SIZE   (APP_MAX_SIZE - BL_IMAGE_HEADER_SIZE - BL_HMAC_TAG_SIZE)

/* -----------------------------------------------------------------------
 * Internal: simple delay in milliseconds using SysTick
 * (assumes 16MHz HSI, no PLL)
 * ----------------------------------------------------------------------- */
static void delay_ms(uint32_t ms)
{
    SYSTICK_LOAD = SYSTICK_1MS_RELOAD;
    SYSTICK_VAL  = 0U;
    SYSTICK_CTRL = SYSTICK_CTRL_ENABLE | SYSTICK_CTRL_CLKSRC;

    for (uint32_t i = 0; i < ms; i++) {
        while (!(SYSTICK_CTRL & SYSTICK_CTRL_COUNTFLAG)) {
            /* wait for count flag */
        }
    }

    SYSTICK_CTRL = 0U;  /* disable */
}

/* -----------------------------------------------------------------------
 * Internal: print a byte buffer as hex
 * ----------------------------------------------------------------------- */
static void print_hex_buf(const uint8_t *buf, size_t len)
{
    for (size_t i = 0; i < len; i++) {
        uart_print_hex8(buf[i]);
    }
}

/* -----------------------------------------------------------------------
 * bl_verify_app — verify the HMAC-SHA256 tag on the app image
 *
 * Image layout in flash at BL_APP_FLASH_START:
 *   [BL_IMAGE_HEADER_SIZE bytes] header (magic, version, length, crc32)
 *   [header.length bytes]        raw binary image
 *   [BL_HMAC_TAG_SIZE bytes]     HMAC-SHA256 tag
 *
 * The HMAC covers: header bytes + raw image bytes.
 * ----------------------------------------------------------------------- */
int bl_verify_app(void)
{
    const uint8_t *flash_base = (const uint8_t *)BL_APP_FLASH_START;
    const bl_image_header_t *hdr = (const bl_image_header_t *)flash_base;

    uart_puts("[BL] Verifying application image...\n");

    /* 1. Check magic */
    if (hdr->magic != BL_IMAGE_MAGIC) {
        uart_puts("[BL] ERROR: Bad magic number (0x");
        uart_print_hex32(hdr->magic);
        uart_puts("), expected 0xB007AB1E\n");
        return -1;
    }

    /* 2. Sanity-check reported image length */
    uint32_t img_len = hdr->length;
    if (img_len == 0U || img_len > MAX_IMAGE_SIZE) {
        uart_puts("[BL] ERROR: Invalid image length\n");
        return -1;
    }

    uart_puts("[BL] Image version: 0x");
    uart_print_hex32(hdr->version);
    uart_puts(", length: 0x");
    uart_print_hex32(img_len);
    uart_puts(" bytes\n");

    /* 3. Verify CRC-32 over raw image bytes */
    const uint8_t *img_data = flash_base + BL_IMAGE_HEADER_SIZE;
    uint32_t computed_crc = crc32(img_data, img_len);
    if (computed_crc != hdr->crc32) {
        uart_puts("[BL] ERROR: CRC-32 mismatch. Got 0x");
        uart_print_hex32(computed_crc);
        uart_puts(", expected 0x");
        uart_print_hex32(hdr->crc32);
        uart_puts("\n");
        return -1;
    }
    uart_puts("[BL] CRC-32 OK\n");

    /* 4. Compute HMAC-SHA256 over (header || raw image) */
    uint8_t computed_hmac[SHA256_DIGEST_SIZE];
    hmac_sha256_ctx_t hmac_ctx;

    hmac_sha256_init(&hmac_ctx, BL_HMAC_KEY, sizeof(BL_HMAC_KEY));
    /* Feed header */
    hmac_sha256_update(&hmac_ctx, flash_base, BL_IMAGE_HEADER_SIZE);
    /* Feed raw image */
    hmac_sha256_update(&hmac_ctx, img_data, img_len);
    hmac_sha256_final(&hmac_ctx, computed_hmac);

    /* 5. The stored tag immediately follows the image data */
    const uint8_t *stored_tag = img_data + img_len;

    /* 6. Constant-time comparison */
    if (crypto_memcmp(computed_hmac, stored_tag, SHA256_DIGEST_SIZE) != 0) {
        uart_puts("[BL] ERROR: HMAC-SHA256 mismatch!\n");
        uart_puts("[BL]   Computed: ");
        print_hex_buf(computed_hmac, SHA256_DIGEST_SIZE);
        uart_puts("\n");
        uart_puts("[BL]   Stored:   ");
        print_hex_buf(stored_tag, SHA256_DIGEST_SIZE);
        uart_puts("\n");
        return -1;
    }

    uart_puts("[BL] HMAC-SHA256 OK — image authentic\n");
    return 0;
}

/* -----------------------------------------------------------------------
 * bl_jump_to_app — relocate vector table and branch to reset handler
 *
 * app_base MUST point to the application's vector table, i.e. AFTER
 * the signed image header.  Layout at app_base:
 *   [0x00] Initial MSP value
 *   [0x04] Reset handler address (Thumb bit may be set or clear)
 * ----------------------------------------------------------------------- */
void bl_jump_to_app(uint32_t app_base)
{
    /* Disable SysTick and all interrupts */
    SYSTICK_CTRL = 0U;

    /* Read the app's initial stack pointer and reset handler */
    uint32_t app_sp  = *(volatile uint32_t *)(app_base);
    uint32_t app_pc  = *(volatile uint32_t *)(app_base + 4U);

    uart_puts("[BL] Jumping to application at 0x");
    uart_print_hex32(app_base);
    uart_puts("\n");

    /* Relocate the vector table */
    SCB_VTOR = app_base;

    /* Set main stack pointer */
    __asm volatile (
        "msr msp, %0\n"
        :: "r" (app_sp)
        : "memory"
    );

    /* Branch to app reset handler (cast to function pointer) */
    typedef void (*reset_handler_t)(void);
    reset_handler_t reset_handler = (reset_handler_t)(app_pc | 1U); /* Thumb bit */
    reset_handler();

    /* Unreachable */
    while (1) { }
}

/* -----------------------------------------------------------------------
 * bl_system_reset — trigger a SYSRESETREQ via SCB_AIRCR
 * ----------------------------------------------------------------------- */
void bl_system_reset(void)
{
    uart_puts("[BL] System resetting...\n");
    /* Data sync barrier before reset */
    __asm volatile ("dsb" ::: "memory");
    SCB_AIRCR = SCB_AIRCR_VECTKEY | SCB_AIRCR_SYSRESETREQ;
    /* Should never reach here */
    while (1) { }
}

/* -----------------------------------------------------------------------
 * bl_firmware_update — receive a signed firmware image over UART
 *
 * Protocol:
 *   HOST → DEVICE:
 *     4 bytes  'FWUP' magic (0x46 0x57 0x55 0x50)
 *     4 bytes  Total image length (little-endian u32)
 *     N bytes  Signed image (in 128-byte chunks)
 *              Device sends ACK (0x06) per chunk, or NAK (0x15) on error
 *     4 bytes  Session CRC-32 over all preceding bytes (little-endian u32)
 *
 *   DEVICE → HOST per chunk: 0x06 (ACK) or 0x15 (NAK + retransmit)
 *   DEVICE → HOST at end:    0x06 (success) or 0x15 (failure)
 *
 * After successful reception:
 *   1. Verify session CRC-32
 *   2. Verify image header CRC-32
 *   3. Verify HMAC-SHA256
 *   4. Unlock + erase app flash
 *   5. Program image (header + payload) to flash
 *   6. Lock flash
 *   7. Reboot
 * ----------------------------------------------------------------------- */

/* Receive buffer for the complete signed image (header + image + HMAC tag).
 * Placed in .bss so it's zero-initialised by startup.s.
 * This is a large buffer — ensure SRAM is sufficient for your target.
 * For STM32F407: 128KB SRAM, buffer is up to ~65KB (bootloader 64KB app).
 * In a real product, stream-write to flash in chunks instead. */
static uint8_t rx_image_buf[BL_IMAGE_HEADER_SIZE + 64U*1024U + BL_HMAC_TAG_SIZE];

int bl_firmware_update(void)
{
    uint8_t  magic_buf[4];
    uint32_t total_len;
    uint32_t session_crc_recv;

    uart_puts("[BL] Firmware update mode. Waiting for image...\n");
    uart_puts("[BL] Send: 4-byte magic 'FWUP', then 4-byte LE length, then data.\n");

    /* 1. Read magic */
    uart_read(magic_buf, 4U);
    uint32_t magic = (uint32_t)magic_buf[0]
                   | ((uint32_t)magic_buf[1] << 8)
                   | ((uint32_t)magic_buf[2] << 16)
                   | ((uint32_t)magic_buf[3] << 24);

    /* Compare as big-endian: 'FWUP' = 0x46575550 */
    if (magic != 0x46575550U) {
        uart_puts("[BL] ERROR: Invalid update magic\n");
        uart_putc(NAK);
        return -1;
    }
    uart_putc(ACK);

    /* 2. Read total image length (little-endian u32) */
    uint8_t len_buf[4];
    uart_read(len_buf, 4U);
    total_len = (uint32_t)len_buf[0]
              | ((uint32_t)len_buf[1] << 8)
              | ((uint32_t)len_buf[2] << 16)
              | ((uint32_t)len_buf[3] << 24);

    if (total_len == 0U || total_len > sizeof(rx_image_buf)) {
        uart_puts("[BL] ERROR: Image too large (max ");
        uart_print_hex32((uint32_t)sizeof(rx_image_buf));
        uart_puts(" bytes)\n");
        uart_putc(NAK);
        return -1;
    }

    uart_puts("[BL] Receiving ");
    uart_print_hex32(total_len);
    uart_puts(" bytes...\n");
    uart_putc(ACK);

    /* 3. Receive image data in CHUNK_SIZE blocks */
    uint32_t received  = 0U;
    uint32_t crc_accum = 0xFFFFFFFFU;  /* running CRC over header + data */

    /* Include magic and length bytes in session CRC */
    crc_accum = crc32_update(crc_accum, magic_buf, 4U);
    crc_accum = crc32_update(crc_accum, len_buf, 4U);

    while (received < total_len) {
        uint32_t chunk = total_len - received;
        if (chunk > CHUNK_SIZE) {
            chunk = CHUNK_SIZE;
        }

        uint8_t retries = 0U;
        int chunk_ok = 0;

        while (retries < MAX_RETRIES && !chunk_ok) {
            uart_read(rx_image_buf + received, chunk);

            /* CRC over this chunk */
            uint32_t chunk_crc = crc32(rx_image_buf + received, chunk);

            /* Send chunk CRC to host for verification */
            uint8_t crc_resp[4];
            crc_resp[0] = (uint8_t)(chunk_crc);
            crc_resp[1] = (uint8_t)(chunk_crc >> 8);
            crc_resp[2] = (uint8_t)(chunk_crc >> 16);
            crc_resp[3] = (uint8_t)(chunk_crc >> 24);
            uart_write(crc_resp, 4U);

            /* Wait for host ACK/NAK */
            uint8_t resp = uart_getc();
            if (resp == ACK) {
                crc_accum = crc32_update(crc_accum, rx_image_buf + received, chunk);
                chunk_ok = 1;
            } else {
                retries++;
                uart_puts("[BL] Chunk NAK, retry ");
                uart_print_hex8(retries);
                uart_puts("\n");
            }
        }

        if (!chunk_ok) {
            uart_puts("[BL] ERROR: Too many chunk retries, aborting\n");
            uart_putc(NAK);
            return -1;
        }

        received += chunk;

        /* Progress indicator */
        if ((received % (4U * CHUNK_SIZE)) == 0U || received == total_len) {
            uart_puts("[BL] Progress: 0x");
            uart_print_hex32(received);
            uart_puts(" / 0x");
            uart_print_hex32(total_len);
            uart_puts("\n");
        }
    }

    /* 4. Read and verify session CRC-32 */
    uint8_t scrc_buf[4];
    uart_read(scrc_buf, 4U);
    session_crc_recv = (uint32_t)scrc_buf[0]
                     | ((uint32_t)scrc_buf[1] << 8)
                     | ((uint32_t)scrc_buf[2] << 16)
                     | ((uint32_t)scrc_buf[3] << 24);

    uint32_t session_crc_calc = crc_accum ^ 0xFFFFFFFFU;

    if (session_crc_calc != session_crc_recv) {
        uart_puts("[BL] ERROR: Session CRC mismatch. Got 0x");
        uart_print_hex32(session_crc_calc);
        uart_puts(", expected 0x");
        uart_print_hex32(session_crc_recv);
        uart_puts("\n");
        uart_putc(NAK);
        return -1;
    }
    uart_puts("[BL] Session CRC OK\n");

    /* 5. Validate the received image header */
    const bl_image_header_t *hdr = (const bl_image_header_t *)rx_image_buf;

    if (hdr->magic != BL_IMAGE_MAGIC) {
        uart_puts("[BL] ERROR: Invalid image magic in received data\n");
        uart_putc(NAK);
        return -1;
    }

    uint32_t img_len = hdr->length;
    if (img_len == 0U || img_len + BL_IMAGE_HEADER_SIZE + BL_HMAC_TAG_SIZE > total_len) {
        uart_puts("[BL] ERROR: Inconsistent image length in header\n");
        uart_putc(NAK);
        return -1;
    }

    /* 6. Verify image CRC-32 */
    const uint8_t *img_data = rx_image_buf + BL_IMAGE_HEADER_SIZE;
    uint32_t img_crc = crc32(img_data, img_len);
    if (img_crc != hdr->crc32) {
        uart_puts("[BL] ERROR: Image CRC mismatch\n");
        uart_putc(NAK);
        return -1;
    }
    uart_puts("[BL] Image CRC OK\n");

    /* 7. Verify HMAC-SHA256 */
    uint8_t computed_hmac[SHA256_DIGEST_SIZE];
    hmac_sha256_ctx_t hmac_ctx;
    hmac_sha256_init(&hmac_ctx, BL_HMAC_KEY, sizeof(BL_HMAC_KEY));
    hmac_sha256_update(&hmac_ctx, rx_image_buf, BL_IMAGE_HEADER_SIZE);
    hmac_sha256_update(&hmac_ctx, img_data, img_len);
    hmac_sha256_final(&hmac_ctx, computed_hmac);

    const uint8_t *stored_tag = img_data + img_len;
    if (crypto_memcmp(computed_hmac, stored_tag, SHA256_DIGEST_SIZE) != 0) {
        uart_puts("[BL] ERROR: HMAC verification failed on received image\n");
        uart_putc(NAK);
        return -1;
    }
    uart_puts("[BL] HMAC OK\n");

    /* 8. Program flash */
    uart_puts("[BL] Erasing app flash region...\n");

    flash_err_t ferr = flash_unlock();
    if (ferr != FLASH_OK) {
        uart_puts("[BL] ERROR: Flash unlock failed\n");
        uart_putc(NAK);
        return -1;
    }

    ferr = flash_erase_app_region();
    if (ferr != FLASH_OK) {
        uart_puts("[BL] ERROR: Flash erase failed\n");
        flash_lock();
        uart_putc(NAK);
        return -1;
    }
    uart_puts("[BL] Erase complete. Programming...\n");

    /* Write header + image + HMAC tag = total_len bytes */
    ferr = flash_write(APP_FLASH_START, rx_image_buf, total_len);
    if (ferr != FLASH_OK) {
        uart_puts("[BL] ERROR: Flash write failed\n");
        flash_lock();
        uart_putc(NAK);
        return -1;
    }

    flash_lock();
    uart_puts("[BL] Flash programming complete\n");

    /* 9. Verify flash contents match buffer */
    if (flash_verify(APP_FLASH_START, rx_image_buf, total_len) != 0) {
        uart_puts("[BL] ERROR: Flash verify mismatch after write\n");
        uart_putc(NAK);
        return -1;
    }
    uart_puts("[BL] Flash verify OK\n");

    /* 10. Success */
    uart_putc(ACK);
    uart_puts("[BL] Update successful! Rebooting in 1 second...\n");

    delay_ms(1000U);
    bl_system_reset();

    return 0;  /* unreachable */
}

/* -----------------------------------------------------------------------
 * bootloader_main — entry point called from startup.s
 * ----------------------------------------------------------------------- */
void bootloader_main(void)
{
    /* APB2 clock = 16 MHz HSI, no PLL, no APB2 prescaler.
     * USART1 is on APB2 (unlike USART2/3 which are on APB1). */
    uart_init(16000000U, 115200U);

    uart_puts("\n");
    uart_puts("===========================================\n");
    uart_puts(" Secure Bootloader v1.0 — STM32F407\n");
    uart_puts(" Built: " __DATE__ " " __TIME__ "\n");
    uart_puts("===========================================\n");
    uart_puts("[BL] UART initialised at 115200 baud\n");

    /* Check for firmware update request
     * If the host sends 'U' within UPDATE_TIMEOUT_MS, enter update mode. */
    uart_puts("[BL] Press 'U' within 3 seconds for firmware update...\n");

    int update_requested = 0;
    for (uint32_t t = 0; t < UPDATE_TIMEOUT_MS; t++) {
        delay_ms(1U);
        if (uart_rx_ready()) {
            uint8_t ch = uart_getc();
            if (ch == (uint8_t)'U' || ch == (uint8_t)'u') {
                update_requested = 1;
                break;
            }
        }
    }

    if (update_requested) {
        uart_puts("[BL] Entering firmware update mode\n");
        int ret = bl_firmware_update();
        if (ret != 0) {
            uart_puts("[BL] Update failed. Halting.\n");
            while (1) { }
        }
        /* bl_firmware_update resets the device on success */
    }

    /* Verify the application image */
    int verify_result = bl_verify_app();

    if (verify_result != 0) {
        uart_puts("[BL] SECURE BOOT FAILED — halting.\n");
        uart_puts("[BL] Send 'U' and reset to enter update mode.\n");
        /* Halt — never jump to an unverified image */
        while (1) { }
    }

    /* HMAC verified — jump to application.
     * Skip the 16-byte image header so bl_jump_to_app receives the
     * actual application vector table (initial SP at [0], Reset at [4]). */
    bl_jump_to_app(BL_APP_FLASH_START + BL_IMAGE_HEADER_SIZE);

    /* Should never reach here */
    while (1) { }
}
