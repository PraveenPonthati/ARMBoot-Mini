/*
 * flash.c — STM32F4 internal flash driver
 *
 * Reference: STM32F407 Reference Manual (RM0090) §3
 * No HAL, no CMSIS — direct register writes only.
 *
 * STM32F407 flash memory sector map:
 *   Sector 0:  0x08000000 -  0x08003FFF   16 KB
 *   Sector 1:  0x08004000 -  0x08007FFF   16 KB
 *   Sector 2:  0x08008000 -  0x0800BFFF   16 KB
 *   Sector 3:  0x0800C000 -  0x0800FFFF   16 KB
 *   Sector 4:  0x08010000 -  0x0801FFFF   64 KB  <-- app starts here
 *   Sector 5:  0x08020000 -  0x0803FFFF  128 KB
 *   Sector 6:  0x08040000 -  0x0805FFFF  128 KB
 *   Sector 7:  0x08060000 -  0x0807FFFF  128 KB
 *   Sector 8:  0x08080000 -  0x0809FFFF  128 KB
 *   Sector 9:  0x080A0000 -  0x080BFFFF  128 KB
 *   Sector 10: 0x080C0000 -  0x080DFFFF  128 KB
 *   Sector 11: 0x080E0000 -  0x080FFFFF  128 KB
 */

#include "flash.h"

/* -----------------------------------------------------------------------
 * Flash interface register base (RM0090 §3.8)
 * ----------------------------------------------------------------------- */
#define FLASH_REGS_BASE  0x40023C00U

#define FLASH_ACR   (*(volatile uint32_t *)(FLASH_REGS_BASE + 0x00U))
#define FLASH_KEYR  (*(volatile uint32_t *)(FLASH_REGS_BASE + 0x04U))
#define FLASH_OPTKEYR (*(volatile uint32_t *)(FLASH_REGS_BASE + 0x08U))
#define FLASH_SR    (*(volatile uint32_t *)(FLASH_REGS_BASE + 0x0CU))
#define FLASH_CR    (*(volatile uint32_t *)(FLASH_REGS_BASE + 0x10U))
#define FLASH_OPTCR (*(volatile uint32_t *)(FLASH_REGS_BASE + 0x14U))

/* FLASH_SR bits */
#define FLASH_SR_EOP    (1U << 0)   /* End of operation          */
#define FLASH_SR_OPERR  (1U << 1)   /* Operation error           */
#define FLASH_SR_WRPERR (1U << 4)   /* Write protection error    */
#define FLASH_SR_PGAERR (1U << 5)   /* Programming alignment err */
#define FLASH_SR_PGPERR (1U << 6)   /* Programming parallelism   */
#define FLASH_SR_PGSERR (1U << 7)   /* Programming sequence err  */
#define FLASH_SR_BSY    (1U << 16)  /* Busy                      */

#define FLASH_SR_ERR_MASK (FLASH_SR_OPERR | FLASH_SR_WRPERR | \
                           FLASH_SR_PGAERR | FLASH_SR_PGPERR | FLASH_SR_PGSERR)

/* FLASH_CR bits */
#define FLASH_CR_PG        (1U << 0)        /* Programming enable        */
#define FLASH_CR_SER       (1U << 1)        /* Sector erase              */
#define FLASH_CR_MER       (1U << 2)        /* Mass erase                */
#define FLASH_CR_SNB_SHIFT 3U               /* Sector number bit offset  */
#define FLASH_CR_SNB_MASK  (0xFU << FLASH_CR_SNB_SHIFT)
#define FLASH_CR_PSIZE_X32 (2U << 8)        /* 32-bit parallelism        */
#define FLASH_CR_STRT      (1U << 16)       /* Start erase               */
#define FLASH_CR_LOCK      (1U << 31)       /* Lock bit                  */

/* Unlock keys (RM0090 §3.6.2) */
#define FLASH_KEY1  0x45670123U
#define FLASH_KEY2  0xCDEF89ABU

/* -----------------------------------------------------------------------
 * Sector address map
 * ----------------------------------------------------------------------- */
typedef struct {
    uint32_t start;
    uint32_t end;
} sector_info_t;

static const sector_info_t sector_map[12] = {
    { 0x08000000U, 0x08003FFFU },  /* S0   16KB */
    { 0x08004000U, 0x08007FFFU },  /* S1   16KB */
    { 0x08008000U, 0x0800BFFFU },  /* S2   16KB */
    { 0x0800C000U, 0x0800FFFFU },  /* S3   16KB */
    { 0x08010000U, 0x0801FFFFU },  /* S4   64KB */
    { 0x08020000U, 0x0803FFFFU },  /* S5  128KB */
    { 0x08040000U, 0x0805FFFFU },  /* S6  128KB */
    { 0x08060000U, 0x0807FFFFU },  /* S7  128KB */
    { 0x08080000U, 0x0809FFFFU },  /* S8  128KB */
    { 0x080A0000U, 0x080BFFFFU },  /* S9  128KB */
    { 0x080C0000U, 0x080DFFFFU },  /* S10 128KB */
    { 0x080E0000U, 0x080FFFFFU },  /* S11 128KB */
};

/* -----------------------------------------------------------------------
 * flash_wait_busy — spin until BSY=0
 * ----------------------------------------------------------------------- */
void flash_wait_busy(void)
{
    while (FLASH_SR & FLASH_SR_BSY) {
        /* spin */
    }
}

/* -----------------------------------------------------------------------
 * flash_unlock — write key sequence to FLASH_KEYR
 * ----------------------------------------------------------------------- */
flash_err_t flash_unlock(void)
{
    if (!(FLASH_CR & FLASH_CR_LOCK)) {
        return FLASH_OK;  /* already unlocked */
    }

    FLASH_KEYR = FLASH_KEY1;
    FLASH_KEYR = FLASH_KEY2;

    if (FLASH_CR & FLASH_CR_LOCK) {
        return FLASH_ERR_LOCK;  /* still locked — wrong state */
    }
    return FLASH_OK;
}

/* -----------------------------------------------------------------------
 * flash_lock
 * ----------------------------------------------------------------------- */
void flash_lock(void)
{
    FLASH_CR |= FLASH_CR_LOCK;
}

/* -----------------------------------------------------------------------
 * flash_addr_to_sector
 * ----------------------------------------------------------------------- */
int flash_addr_to_sector(uint32_t addr)
{
    for (int i = 0; i < 12; i++) {
        if (addr >= sector_map[i].start && addr <= sector_map[i].end) {
            return i;
        }
    }
    return -1;
}

/* -----------------------------------------------------------------------
 * flash_erase_sector — erase one sector
 * ----------------------------------------------------------------------- */
flash_err_t flash_erase_sector(uint32_t sector)
{
    if (sector > 11U) {
        return FLASH_ERR_RANGE;
    }

    flash_wait_busy();

    /* Clear error flags */
    FLASH_SR = FLASH_SR_ERR_MASK | FLASH_SR_EOP;

    /* Set PSIZE=32-bit, sector number, SER */
    FLASH_CR = FLASH_CR_PSIZE_X32
             | ((sector << FLASH_CR_SNB_SHIFT) & FLASH_CR_SNB_MASK)
             | FLASH_CR_SER;

    /* Start erase */
    FLASH_CR |= FLASH_CR_STRT;

    flash_wait_busy();

    /* Check for errors */
    if (FLASH_SR & FLASH_SR_ERR_MASK) {
        FLASH_CR = 0U;
        return FLASH_ERR_ERASE;
    }

    FLASH_CR = 0U;
    return FLASH_OK;
}

/* -----------------------------------------------------------------------
 * flash_erase_app_region — erase sectors 4..11
 * ----------------------------------------------------------------------- */
flash_err_t flash_erase_app_region(void)
{
    for (uint32_t s = APP_FLASH_SECTOR; s <= 11U; s++) {
        flash_err_t err = flash_erase_sector(s);
        if (err != FLASH_OK) {
            return err;
        }
    }
    return FLASH_OK;
}

/* -----------------------------------------------------------------------
 * flash_write — write len bytes from buf to dest address
 * Requirements: erased, 4-byte aligned, length multiple of 4
 * ----------------------------------------------------------------------- */
flash_err_t flash_write(uint32_t dest, const uint8_t *buf, size_t len)
{
    /* Validate range */
    if (dest < APP_FLASH_START) {
        return FLASH_ERR_RANGE;
    }
    if (dest & 0x3U) {
        return FLASH_ERR_ALIGN;
    }
    if (len & 0x3U) {
        return FLASH_ERR_ALIGN;
    }

    flash_wait_busy();

    /* Clear error flags */
    FLASH_SR = FLASH_SR_ERR_MASK | FLASH_SR_EOP;

    /* Enable programming with 32-bit parallelism */
    FLASH_CR = FLASH_CR_PSIZE_X32 | FLASH_CR_PG;

    volatile uint32_t *dst32 = (volatile uint32_t *)dest;
    const uint8_t *src = buf;
    size_t words = len / 4U;

    for (size_t i = 0; i < words; i++) {
        /* Assemble little-endian word from bytes */
        uint32_t word = (uint32_t)src[0]
                      | ((uint32_t)src[1] << 8)
                      | ((uint32_t)src[2] << 16)
                      | ((uint32_t)src[3] << 24);
        src += 4;

        *dst32++ = word;

        flash_wait_busy();

        if (FLASH_SR & FLASH_SR_ERR_MASK) {
            FLASH_CR = 0U;
            return FLASH_ERR_PROG;
        }
    }

    FLASH_CR = 0U;
    return FLASH_OK;
}

/* -----------------------------------------------------------------------
 * flash_verify — compare flash contents against a buffer
 * ----------------------------------------------------------------------- */
int flash_verify(uint32_t addr, const uint8_t *buf, size_t len)
{
    const uint8_t *flash_ptr = (const uint8_t *)addr;
    for (size_t i = 0; i < len; i++) {
        if (flash_ptr[i] != buf[i]) {
            return -1;
        }
    }
    return 0;
}
