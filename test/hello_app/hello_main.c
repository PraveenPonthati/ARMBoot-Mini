/*
 * hello_main.c — Hello World test application for the secure bootloader.
 *
 * This is the payload the bootloader loads, HMAC-verifies, and jumps to.
 * It uses USART1 (PA9=TX, PA10=RX, AF7) which QEMU netduinoplus2 maps
 * to its serial0 port (visible via -serial stdio).
 *
 * No standard library — freestanding C99.
 */

#include <stdint.h>

/* -----------------------------------------------------------------------
 * Register definitions
 * ----------------------------------------------------------------------- */
#define RCC_BASE    0x40023800U
#define GPIOA_BASE  0x40020000U
#define USART1_BASE 0x40011000U

#define RCC_AHB1ENR (*(volatile uint32_t *)(RCC_BASE + 0x30U))
#define RCC_APB2ENR (*(volatile uint32_t *)(RCC_BASE + 0x44U))

#define GPIOA_MODER (*(volatile uint32_t *)(GPIOA_BASE + 0x00U))
#define GPIOA_AFRH  (*(volatile uint32_t *)(GPIOA_BASE + 0x24U))

#define USART1_SR   (*(volatile uint32_t *)(USART1_BASE + 0x00U))
#define USART1_DR   (*(volatile uint32_t *)(USART1_BASE + 0x04U))
#define USART1_BRR  (*(volatile uint32_t *)(USART1_BASE + 0x08U))
#define USART1_CR1  (*(volatile uint32_t *)(USART1_BASE + 0x0CU))

#define USART_SR_TXE (1U << 7)

/* -----------------------------------------------------------------------
 * UART helpers
 * ----------------------------------------------------------------------- */
static void app_uart_init(void)
{
    /* Enable GPIOA and USART1 clocks */
    RCC_AHB1ENR |= (1U << 0);   /* GPIOAEN  */
    RCC_APB2ENR |= (1U << 4);   /* USART1EN */
    (void)RCC_APB2ENR;

    /* PA9, PA10 → Alternate Function mode (10b) */
    GPIOA_MODER &= ~((0x3U << 18) | (0x3U << 20));
    GPIOA_MODER |=   (0x2U << 18) | (0x2U << 20);

    /* AF7 for PA9 (index 1 in AFRH) and PA10 (index 2 in AFRH) */
    GPIOA_AFRH &= ~((0xFU << 4) | (0xFU << 8));
    GPIOA_AFRH |=   (0x7U << 4) | (0x7U << 8);

    /* 115200 baud @ 16 MHz HSI: BRR = 16000000 / 115200 ≈ 139 */
    USART1_CR1 = 0U;
    USART1_BRR = 139U;
    USART1_CR1 = (1U << 3) | (1U << 2) | (1U << 13); /* TE | RE | UE */
}

static void app_putc(uint8_t c)
{
    while (!(USART1_SR & USART_SR_TXE)) { }
    USART1_DR = c;
}

static void app_puts(const char *s)
{
    while (*s) {
        if (*s == '\n') app_putc('\r');
        app_putc((uint8_t)*s++);
    }
}

/* -----------------------------------------------------------------------
 * Simple busy-loop delay (rough, ~ms at 16 MHz HSI)
 * ----------------------------------------------------------------------- */
static void app_delay_ms(uint32_t ms)
{
    volatile uint32_t n = ms * 1600U;
    while (n--) { }
}

/* -----------------------------------------------------------------------
 * app_main — called from hello_startup.s after .data/.bss initialisation
 * ----------------------------------------------------------------------- */
void app_main(void)
{
    app_uart_init();

    app_puts("\n");
    app_puts("*******************************************\n");
    app_puts("* Hello from the secure bootloader payload!\n");
    app_puts("* HMAC-SHA256 verification: PASSED\n");
    app_puts("* Target: STM32F407 / QEMU netduinoplus2\n");
    app_puts("* Toolchain: arm-none-eabi-gcc (Thumb-2)\n");
    app_puts("* No stdlib, no HAL, pure registers.\n");
    app_puts("*******************************************\n");

    uint32_t tick = 0;

    while (1) {
        app_puts("[APP] tick=");

        /* Print tick as decimal without printf */
        char buf[12];
        int i = 11;
        buf[i] = '\0';
        uint32_t n = tick;
        if (n == 0U) {
            buf[--i] = '0';
        } else {
            while (n > 0U && i > 0) {
                buf[--i] = (char)('0' + (n % 10U));
                n /= 10U;
            }
        }
        app_puts(buf + i);
        app_puts("\n");

        tick++;
        app_delay_ms(1000U);
    }
}
