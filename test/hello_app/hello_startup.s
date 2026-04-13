/**
 * hello_startup.s — Minimal startup for the Hello World test application.
 *
 * This is the app that the bootloader loads and jumps to after
 * successful HMAC verification.
 *
 * The vector table must be at the app's flash base (0x08010000).
 * The bootloader relocates SCB->VTOR there before branching.
 */

    .syntax unified
    .cpu    cortex-m4
    .thumb

    .section .isr_vector, "a", %progbits
    .type   app_vectors, %object
app_vectors:
    .word   _app_estack          /* Initial Stack Pointer  */
    .word   App_Reset_Handler    /* Reset handler          */
    .word   App_NMI              /* NMI                    */
    .word   App_HardFault        /* Hard Fault             */
    .rept   (256 - 4)
    .word   App_Default          /* All other IRQs         */
    .endr

    .section .text.App_Reset_Handler
    .type   App_Reset_Handler, %function
    .global App_Reset_Handler
    .thumb_func

App_Reset_Handler:
    /* Set stack pointer */
    ldr     r0, =_app_estack
    msr     msp, r0

    /* Copy .data from flash to SRAM */
    ldr     r1, =_app_sidata
    ldr     r2, =_app_sdata
    ldr     r3, =_app_edata
    b       app_copy_check
app_copy_loop:
    ldr     r0, [r1], #4
    str     r0, [r2], #4
app_copy_check:
    cmp     r2, r3
    bcc     app_copy_loop

    /* Zero .bss */
    ldr     r2, =_app_sbss
    ldr     r3, =_app_ebss
    mov     r0, #0
    b       app_zero_check
app_zero_loop:
    str     r0, [r2], #4
app_zero_check:
    cmp     r2, r3
    bcc     app_zero_loop

    /* Jump to C main */
    bl      app_main

    /* Should never return */
app_spin:
    b       app_spin

    .size App_Reset_Handler, .-App_Reset_Handler

    /* Default weak handlers */
    .macro WEAK_APP name
    .section .text.\name
    .type   \name, %function
    .global \name
    .weak   \name
    .thumb_func
\name:
    b .
    .size \name, .-\name
    .endm

    WEAK_APP App_NMI
    WEAK_APP App_HardFault
    WEAK_APP App_Default
