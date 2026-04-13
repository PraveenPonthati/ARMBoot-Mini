#ifndef BOOTLOADER_H
#define BOOTLOADER_H

#include <stdint.h>
#include <stddef.h>

/*
 * bootloader.h — Top-level bootloader interface
 *
 * Secure boot flow:
 *   1. UART early init
 *   2. Verify app HMAC-SHA256 (stored in last 32 bytes of image)
 *   3. If valid: jump to app
 *   4. If invalid (or update requested): enter firmware update mode
 */

/* -----------------------------------------------------------------------
 * Memory layout constants (must match linker.ld)
 * ----------------------------------------------------------------------- */
#define BL_APP_FLASH_START   0x08010000U  /* app vector table base         */
#define BL_APP_MAX_SIZE      (960U*1024U) /* maximum app image size        */
#define BL_HMAC_TAG_SIZE     32U          /* SHA-256 output in bytes       */

/*
 * Signed image format (produced by tools/sign_image.py):
 *
 *   [ 4 bytes ] Magic  = 0xB007AB1E
 *   [ 4 bytes ] Version (u32, big-endian)
 *   [ 4 bytes ] Image length in bytes (excl. header and HMAC tag, u32 BE)
 *   [ 4 bytes ] CRC-32 of image bytes (u32 BE)
 *   [ N bytes ] Raw binary image
 *   [32 bytes ] HMAC-SHA256 tag (over magic+version+length+crc+image)
 *
 * The bootloader reads the header, verifies CRC, then verifies the HMAC.
 */
#define BL_IMAGE_MAGIC        0xB007AB1EU

/* Image header (packed, no padding) */
typedef struct __attribute__((packed)) {
    uint32_t magic;      /* BL_IMAGE_MAGIC                              */
    uint32_t version;    /* firmware version (big-endian u32)           */
    uint32_t length;     /* raw image size in bytes                     */
    uint32_t crc32;      /* CRC-32 of the raw image bytes               */
} bl_image_header_t;

#define BL_IMAGE_HEADER_SIZE  sizeof(bl_image_header_t)  /* 16 bytes */

/* -----------------------------------------------------------------------
 * HMAC key (stored in bootloader flash; replace with a real key in prod)
 * The key is the same value embedded by sign_image.py for testing.
 * ----------------------------------------------------------------------- */
extern const uint8_t BL_HMAC_KEY[32];

/* -----------------------------------------------------------------------
 * Secure boot verification
 * ----------------------------------------------------------------------- */

/* Verify the HMAC-SHA256 tag on the application image.
 * Returns 0 on success (image authentic), -1 on failure (halt required). */
int bl_verify_app(void);

/* -----------------------------------------------------------------------
 * Jump to application
 * ----------------------------------------------------------------------- */

/* Disable interrupts, set the app's vector table, switch MSP, and branch
 * to the app's reset handler. Never returns. */
void bl_jump_to_app(uint32_t app_base);

/* -----------------------------------------------------------------------
 * Firmware update over UART
 * ----------------------------------------------------------------------- */

/*
 * Wait for a new signed image from the host (length-prefixed protocol).
 *
 * Protocol (host → device):
 *   4 bytes  'FWUP' magic
 *   4 bytes  Total signed-image length (little-endian u32)
 *   N bytes  Signed image data (header + raw binary + HMAC tag)
 *   4 bytes  Session CRC-32 over all preceding bytes (little-endian u32)
 *
 * Device ACKs each 128-byte chunk with 0x06 (ACK) or 0x15 (NAK).
 * On reception error the device sends 0x15 and waits for retransmit.
 * On success the device sends 0x06 and waits for next chunk.
 * After last chunk: device verifies CRC + HMAC, programs flash, reboots.
 *
 * Returns 0 on success, -1 on error.
 */
int bl_firmware_update(void);

/* -----------------------------------------------------------------------
 * System reset
 * ----------------------------------------------------------------------- */
void bl_system_reset(void);

/* -----------------------------------------------------------------------
 * Entry point called from startup.s
 * ----------------------------------------------------------------------- */
void bootloader_main(void);

#endif /* BOOTLOADER_H */
