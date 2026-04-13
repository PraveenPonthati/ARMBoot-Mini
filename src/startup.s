/**
 * startup.s — ARM Thumb-2 reset handler for STM32F407 / QEMU netduino2
 *
 * Responsibilities:
 *   1. Set the main stack pointer from the linker-defined _estack symbol
 *   2. Copy .data section from FLASH (LMA) to SRAM (VMA)
 *   3. Zero the .bss section
 *   4. Call SystemInit (weak no-op by default)
 *   5. Call bootloader_main()
 *   6. Spin forever if bootloader_main returns (should never happen)
 *
 * All symbols (_estack, _sidata, _sdata, _edata, _sbss, _ebss)
 * are provided by the linker script.
 */

    .syntax unified
    .cpu    cortex-m4
    .thumb

/* -----------------------------------------------------------------------
 * Interrupt Vector Table
 * Must be placed at the very start of FLASH (0x08000000) so the
 * Cortex-M4 ROM boot code loads the initial SP and PC from it.
 * ----------------------------------------------------------------------- */
    .section .isr_vector, "a", %progbits
    .type   g_pfnVectors, %object
    .size   g_pfnVectors, .-g_pfnVectors

g_pfnVectors:
    /* Cortex-M core exceptions */
    .word   _estack                 /* 0x00: Initial Stack Pointer        */
    .word   Reset_Handler           /* 0x04: Reset                        */
    .word   NMI_Handler             /* 0x08: Non-Maskable Interrupt        */
    .word   HardFault_Handler       /* 0x0C: Hard Fault                   */
    .word   MemManage_Handler       /* 0x10: MPU Fault                    */
    .word   BusFault_Handler        /* 0x14: Bus Fault                    */
    .word   UsageFault_Handler      /* 0x18: Usage Fault                  */
    .word   0                       /* 0x1C: Reserved                     */
    .word   0                       /* 0x20: Reserved                     */
    .word   0                       /* 0x24: Reserved                     */
    .word   0                       /* 0x28: Reserved                     */
    .word   SVC_Handler             /* 0x2C: SVCall                       */
    .word   DebugMon_Handler        /* 0x30: Debug Monitor                */
    .word   0                       /* 0x34: Reserved                     */
    .word   PendSV_Handler          /* 0x38: PendSV                       */
    .word   SysTick_Handler         /* 0x3C: SysTick                      */

    /* STM32F4 peripheral IRQs (first 91 shown, rest padded to 0) */
    /* IRQ0  .. IRQ90 — fill with Default_Handler as needed */
    .rept   91
    .word   Default_Handler
    .endr

/* -----------------------------------------------------------------------
 * Reset Handler
 * ----------------------------------------------------------------------- */
    .section .text.Reset_Handler
    .type   Reset_Handler, %function
    .global Reset_Handler
    .thumb_func

Reset_Handler:
    /* ----------------------------------------------------------------
     * Step 1: Load initial stack pointer explicitly.
     * The hardware already set MSP from vector[0], but we set it here
     * again in software to be safe when running under QEMU with a
     * non-standard entry point.
     * ---------------------------------------------------------------- */
    ldr     r0, =_estack
    msr     msp, r0

    /* ----------------------------------------------------------------
     * Step 2: Copy .data from FLASH (LMA = _sidata) to SRAM (VMA)
     *
     *   r1 = source pointer  (flash LMA start = _sidata)
     *   r2 = dest pointer    (SRAM VMA start  = _sdata)
     *   r3 = dest end        (SRAM VMA end    = _edata)
     * ---------------------------------------------------------------- */
    ldr     r1, =_sidata
    ldr     r2, =_sdata
    ldr     r3, =_edata
    b       copy_data_check

copy_data_loop:
    ldr     r0, [r1], #4       /* load word from flash, advance src  */
    str     r0, [r2], #4       /* store word to SRAM,  advance dst   */

copy_data_check:
    cmp     r2, r3
    bcc     copy_data_loop     /* branch if r2 < r3 */

    /* ----------------------------------------------------------------
     * Step 3: Zero .bss section
     *
     *   r2 = bss start (_sbss)
     *   r3 = bss end   (_ebss)
     * ---------------------------------------------------------------- */
    ldr     r2, =_sbss
    ldr     r3, =_ebss
    mov     r0, #0
    b       zero_bss_check

zero_bss_loop:
    str     r0, [r2], #4       /* store 0, advance pointer */

zero_bss_check:
    cmp     r2, r3
    bcc     zero_bss_loop

    /* ----------------------------------------------------------------
     * Step 4: Call SystemInit (weak — does nothing by default)
     * Some BSPs / CMSIS provide this; ours is a no-op stub.
     * ---------------------------------------------------------------- */
    bl      SystemInit

    /* ----------------------------------------------------------------
     * Step 5: Call bootloader_main()
     * ---------------------------------------------------------------- */
    bl      bootloader_main

    /* ----------------------------------------------------------------
     * Step 6: Should never reach here. Spin forever.
     * ---------------------------------------------------------------- */
infinite_loop:
    b       infinite_loop

    .size   Reset_Handler, .-Reset_Handler

/* -----------------------------------------------------------------------
 * Weak default exception handlers
 * Any of these can be overridden by defining a non-weak function
 * with the same name in a C source file.
 * ----------------------------------------------------------------------- */
    .macro  WEAK_DEFAULT name
    .section .text.\name
    .type   \name, %function
    .global \name
    .weak   \name
    .thumb_func
\name:
    b       .       /* spin */
    .size   \name, .-\name
    .endm

    WEAK_DEFAULT NMI_Handler
    WEAK_DEFAULT HardFault_Handler
    WEAK_DEFAULT MemManage_Handler
    WEAK_DEFAULT BusFault_Handler
    WEAK_DEFAULT UsageFault_Handler
    WEAK_DEFAULT SVC_Handler
    WEAK_DEFAULT DebugMon_Handler
    WEAK_DEFAULT PendSV_Handler
    WEAK_DEFAULT SysTick_Handler
    WEAK_DEFAULT Default_Handler

/* -----------------------------------------------------------------------
 * SystemInit — weak no-op; overridden by bootloader if needed.
 * Unlike exception handlers this MUST return, not spin.
 * ----------------------------------------------------------------------- */
    .section .text.SystemInit
    .type    SystemInit, %function
    .global  SystemInit
    .weak    SystemInit
    .thumb_func
SystemInit:
    bx      lr
    .size   SystemInit, .-SystemInit
