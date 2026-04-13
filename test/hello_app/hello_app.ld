/*
 * Linker script for the Hello World test application.
 *
 * The bootloader occupies flash 0x08000000 - 0x0800FFFF (first 64KB).
 * The application lives in flash starting at 0x08010000.
 * SRAM is shared; the bootloader stack is at the top, so we place
 * the app stack at the very top too (it re-initialises MSP from its
 * own vector table entry before running).
 */

ENTRY(App_Reset_Handler)

MEMORY
{
    FLASH (rx)  : ORIGIN = 0x08010000, LENGTH = 64K
    SRAM  (rwx) : ORIGIN = 0x20000000, LENGTH = 128K
}

_app_estack = ORIGIN(SRAM) + LENGTH(SRAM);

SECTIONS
{
    .text :
    {
        KEEP(*(.isr_vector))
        *(.text)
        *(.text*)
        *(.rodata)
        *(.rodata*)
        . = ALIGN(4);
        _app_etext = .;
    } > FLASH

    .data :
    {
        . = ALIGN(4);
        _app_sdata = .;
        *(.data)
        *(.data*)
        . = ALIGN(4);
        _app_edata = .;
    } > SRAM AT > FLASH

    _app_sidata = LOADADDR(.data);

    .bss :
    {
        . = ALIGN(4);
        _app_sbss = .;
        *(.bss)
        *(.bss*)
        *(COMMON)
        . = ALIGN(4);
        _app_ebss = .;
    } > SRAM

    /DISCARD/ :
    {
        libc.a ( * )
        libm.a ( * )
        libgcc.a ( * )
    }

    .ARM.attributes 0 : { *(.ARM.attributes) }
}
