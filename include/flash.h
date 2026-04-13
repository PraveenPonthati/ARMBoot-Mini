#ifndef FLASH_H
#define FLASH_H

#include <stdint.h>
#include <stddef.h>

/*
 * flash.h — STM32F4 internal flash erase + programming driver
 *
 * Reference: STM32F407 Reference Manual (RM0090) §3 — Flash interface
 *
 * Key characteristics:
 *   - Flash is organised in sectors (not pages like F1/F0)
 *   - Sector sizes vary: S0-S3 = 16KB, S4 = 64KB, S5-S11 = 128KB
 *   - Programming word size can be 8, 16, or 32 bits (we use 32-bit)
 *   - Erase before write is mandatory
 *   - Writes require FLASH_CR.PG + FLASH_CR.PSIZE
 *   - All operations require FLASH_KEYR unlock sequence first
 */

/* Flash base address for STM32F4 */
#define FLASH_BASE_ADDR     0x08000000U

/* Application image starts at sector 4 (offset 64KB) */
#define APP_FLASH_START     0x08010000U
#define APP_FLASH_SECTOR    4U          /* first sector of application    */
#define APP_MAX_SIZE        (960U*1024U)/* 960KB — sectors 4..11          */

/* Flash error codes */
typedef enum {
    FLASH_OK        = 0,
    FLASH_ERR_LOCK  = -1,   /* failed to unlock flash                    */
    FLASH_ERR_ERASE = -2,   /* sector erase error (EOP=0 or error flags) */
    FLASH_ERR_PROG  = -3,   /* programming error (PGAERR/PGPERR/WRPERR)  */
    FLASH_ERR_ALIGN = -4,   /* address or length alignment error          */
    FLASH_ERR_RANGE = -5,   /* address out of writable range              */
} flash_err_t;

/* -----------------------------------------------------------------------
 * Unlock / lock
 * ----------------------------------------------------------------------- */

/* Unlock the flash control register for programming.
 * Must be called before any erase or write. */
flash_err_t flash_unlock(void);

/* Lock the flash control register (re-enables write protection). */
void flash_lock(void);

/* -----------------------------------------------------------------------
 * Erase
 * ----------------------------------------------------------------------- */

/* Erase a single sector by sector number (0..11 for STM32F407).
 * Sectors 0-3 host the bootloader; sectors 4-11 host the application.
 * Returns FLASH_OK on success.
 * NOTE: erasing sector 0-3 would destroy the bootloader — caller must
 * guard against this. */
flash_err_t flash_erase_sector(uint32_t sector);

/* Erase all sectors in the application region (sectors 4..11). */
flash_err_t flash_erase_app_region(void);

/* -----------------------------------------------------------------------
 * Write
 * ----------------------------------------------------------------------- */

/* Write len bytes from buf to the flash address at dest.
 * - dest must be in the application region (>= APP_FLASH_START).
 * - dest must be 4-byte aligned.
 * - len must be a multiple of 4.
 * - The target region must have been erased first.
 * Returns FLASH_OK on success. */
flash_err_t flash_write(uint32_t dest, const uint8_t *buf, size_t len);

/* -----------------------------------------------------------------------
 * Verify
 * ----------------------------------------------------------------------- */

/* Verify that the application region matches the given buffer.
 * Returns 0 if identical, -1 if mismatch. */
int flash_verify(uint32_t addr, const uint8_t *buf, size_t len);

/* -----------------------------------------------------------------------
 * Helpers
 * ----------------------------------------------------------------------- */

/* Return the sector number (0..11) that contains the given address,
 * or -1 if the address is not in internal flash. */
int flash_addr_to_sector(uint32_t addr);

/* Wait until the BSY bit in FLASH_SR is cleared. */
void flash_wait_busy(void);

#endif /* FLASH_H */
