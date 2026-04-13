/*
 * Linker script for STM32F407VG
 * Flash: 1MB at 0x08000000
 * SRAM1: 128KB at 0x20000000
 * SRAM2: 64KB  at 0x2001C000
 *
 * Memory layout:
 *   FLASH: [0x08000000 .. 0x080FFFFF]  1M  (bootloader + app)
 *     Bootloader occupies first 64KB: [0x08000000 .. 0x0800FFFF]
 *     App region:                      [0x08010000 .. 0x080FFFFF]
 *   SRAM:  [0x20000000 .. 0x2001FFFF]  128K
 */

ENTRY(Reset_Handler)

/* Bootloader size limit: 64KB */
_bootloader_size = 64K;

/* Application start in flash (after bootloader) */
_app_flash_start = 0x08010000;

/* HMAC-SHA256 tag appended at end of app image: 32 bytes */
_hmac_tag_size = 32;

MEMORY
{
    FLASH   (rx)  : ORIGIN = 0x08000000, LENGTH = 64K
    SRAM    (rwx) : ORIGIN = 0x20000000, LENGTH = 128K
}

/* Top of stack = end of SRAM */
_estack = ORIGIN(SRAM) + LENGTH(SRAM);

SECTIONS
{
    /* -------------------------------------------------------
     * .text: code + read-only data in FLASH
     * ------------------------------------------------------- */
    .text :
    {
        KEEP(*(.isr_vector))     /* interrupt vector table must be first */
        *(.text)
        *(.text*)
        *(.rodata)
        *(.rodata*)
        . = ALIGN(4);
        _etext = .;              /* end of code in flash */
    } > FLASH

    /* -------------------------------------------------------
     * .data: initialised variables – lives in FLASH at load,
     *        copied to SRAM at runtime by startup code.
     * ------------------------------------------------------- */
    .data :
    {
        . = ALIGN(4);
        _sdata = .;              /* SRAM destination start */
        *(.data)
        *(.data*)
        . = ALIGN(4);
        _edata = .;              /* SRAM destination end */
    } > SRAM AT > FLASH

    /* LMA (load address) of .data in flash */
    _sidata = LOADADDR(.data);

    /* -------------------------------------------------------
     * .bss: zero-initialised variables – SRAM only
     * ------------------------------------------------------- */
    .bss :
    {
        . = ALIGN(4);
        _sbss = .;
        *(.bss)
        *(.bss*)
        *(COMMON)
        . = ALIGN(4);
        _ebss = .;
    } > SRAM

    /* -------------------------------------------------------
     * Heap / stack – grows downward from _estack
     * Minimum heap: 0, minimum stack: 2KB
     * ------------------------------------------------------- */
    ._user_heap_stack :
    {
        . = ALIGN(8);
        PROVIDE(end = .);
        . = . + 0;       /* no heap */
        . = . + 0x800;   /* 2KB stack guard */
        . = ALIGN(8);
    } > SRAM

    /* Discard C++ exception frames */
    /DISCARD/ :
    {
        libc.a ( * )
        libm.a ( * )
        libgcc.a ( * )
    }

    .ARM.attributes 0 : { *(.ARM.attributes) }
}
