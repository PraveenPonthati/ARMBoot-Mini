/*
 * uart.c — Polling UART driver for STM32F4 USART1
 *
 * Target:  STM32F407  (also works on STM32F405 / QEMU netduinoplus2)
 * Pins:    PA9  = USART1_TX  (AF7)
 *          PA10 = USART1_RX  (AF7)
 * Bus:     APB2  (USART1 is on APB2, unlike USART2/3 which are on APB1)
 * QEMU:    netduinoplus2 exposes USART1 as serial0 → -serial stdio works
 *
 * Reference: STM32F407 Reference Manual RM0090, §27 (USART), §8 (GPIO)
 *
 * No HAL, no CMSIS, no standard library — direct register writes only.
 */

#include "uart.h"

/* -----------------------------------------------------------------------
 * Peripheral base addresses
 * ----------------------------------------------------------------------- */
#define RCC_BASE    0x40023800U
#define GPIOA_BASE  0x40020000U
#define USART1_BASE 0x40011000U

/* -----------------------------------------------------------------------
 * RCC registers
 * ----------------------------------------------------------------------- */
#define RCC_AHB1ENR (*(volatile uint32_t *)(RCC_BASE + 0x30U)) /* GPIO clocks */
#define RCC_APB2ENR (*(volatile uint32_t *)(RCC_BASE + 0x44U)) /* USART1 clock */

#define RCC_AHB1ENR_GPIOAEN  (1U << 0)
#define RCC_APB2ENR_USART1EN (1U << 4)

/* -----------------------------------------------------------------------
 * GPIOA registers  (RM0090 §8)
 * ----------------------------------------------------------------------- */
#define GPIOA_MODER   (*(volatile uint32_t *)(GPIOA_BASE + 0x00U))
#define GPIOA_OSPEEDR (*(volatile uint32_t *)(GPIOA_BASE + 0x08U))
#define GPIOA_PUPDR   (*(volatile uint32_t *)(GPIOA_BASE + 0x0CU))
/* AFRH covers pins 8-15 (PA9, PA10 are pins 9 and 10) */
#define GPIOA_AFRH    (*(volatile uint32_t *)(GPIOA_BASE + 0x24U))

/* MODER field values */
#define GPIO_MODER_AF   0x2U   /* Alternate function mode */

/* AF7 = USART1 for PA9, PA10 */
#define GPIO_AF7        0x7U

/* Pin numbers */
#define PA9  9U
#define PA10 10U

/* -----------------------------------------------------------------------
 * USART1 registers  (RM0090 §27.6)
 * ----------------------------------------------------------------------- */
#define USART1_SR  (*(volatile uint32_t *)(USART1_BASE + 0x00U))
#define USART1_DR  (*(volatile uint32_t *)(USART1_BASE + 0x04U))
#define USART1_BRR (*(volatile uint32_t *)(USART1_BASE + 0x08U))
#define USART1_CR1 (*(volatile uint32_t *)(USART1_BASE + 0x0CU))
#define USART1_CR2 (*(volatile uint32_t *)(USART1_BASE + 0x10U))
#define USART1_CR3 (*(volatile uint32_t *)(USART1_BASE + 0x14U))

/* SR bits */
#define USART_SR_RXNE (1U << 5)  /* Read data register not empty */
#define USART_SR_TXE  (1U << 7)  /* Transmit data register empty */

/* CR1 bits */
#define USART_CR1_RE  (1U << 2)  /* Receiver enable  */
#define USART_CR1_TE  (1U << 3)  /* Transmitter enable */
#define USART_CR1_UE  (1U << 13) /* USART enable */

/* -----------------------------------------------------------------------
 * uart_init
 * Configure GPIOA clocks → pin modes → USART1 baud + enable.
 * ----------------------------------------------------------------------- */
void uart_init(uint32_t apb2_hz, uint32_t baud)
{
    /* 1. Enable GPIOA and USART1 clocks */
    RCC_AHB1ENR |= RCC_AHB1ENR_GPIOAEN;
    RCC_APB2ENR |= RCC_APB2ENR_USART1EN;
    (void)RCC_APB2ENR; /* read-back to let clocks settle */

    /* 2. Set PA9 and PA10 to Alternate Function mode */
    GPIOA_MODER &= ~((0x3U << (PA9  * 2)) | (0x3U << (PA10 * 2)));
    GPIOA_MODER |=   (GPIO_MODER_AF << (PA9  * 2))
                   | (GPIO_MODER_AF << (PA10 * 2));

    /* High speed output for PA9, PA10 */
    GPIOA_OSPEEDR |= (0x3U << (PA9  * 2)) | (0x3U << (PA10 * 2));

    /* Pull-up on PA10 (RX) */
    GPIOA_PUPDR &= ~(0x3U << (PA10 * 2));
    GPIOA_PUPDR |=  (0x1U << (PA10 * 2));

    /* 3. Set AF7 for PA9 and PA10 in AFRH (pins 8–15, 4 bits each).
     *    PA9  → AFRH bits [7:4]   (pin 9  → index 9-8 = 1 → shift 1*4 = 4)
     *    PA10 → AFRH bits [11:8]  (pin 10 → index 10-8 = 2 → shift 2*4 = 8)
     */
    GPIOA_AFRH &= ~((0xFU << ((PA9  - 8U) * 4U))
                  | (0xFU << ((PA10 - 8U) * 4U)));
    GPIOA_AFRH |=   (GPIO_AF7 << ((PA9  - 8U) * 4U))
                  | (GPIO_AF7 << ((PA10 - 8U) * 4U));

    /* 4. Configure USART1 */
    USART1_CR1 = 0U; /* disable first */
    USART1_CR2 = 0U;
    USART1_CR3 = 0U;

    /* Baud rate: BRR = apb2_hz / baud  (16x oversampling, OVER8=0)
     * Round to nearest integer to minimise error. */
    USART1_BRR = (apb2_hz + baud / 2U) / baud;

    /* Enable TX, RX, USART */
    USART1_CR1 = USART_CR1_TE | USART_CR1_RE | USART_CR1_UE;
}

/* -----------------------------------------------------------------------
 * uart_putc — transmit one byte (blocking)
 * ----------------------------------------------------------------------- */
void uart_putc(uint8_t c)
{
    while (!(USART1_SR & USART_SR_TXE)) { }
    USART1_DR = (uint32_t)c;
}

/* -----------------------------------------------------------------------
 * uart_getc — receive one byte (blocking)
 * ----------------------------------------------------------------------- */
uint8_t uart_getc(void)
{
    while (!(USART1_SR & USART_SR_RXNE)) { }
    return (uint8_t)(USART1_DR & 0xFFU);
}

/* -----------------------------------------------------------------------
 * uart_puts — transmit NUL-terminated string (\n → \r\n)
 * ----------------------------------------------------------------------- */
void uart_puts(const char *s)
{
    while (*s) {
        if (*s == '\n') {
            uart_putc('\r');
        }
        uart_putc((uint8_t)*s);
        s++;
    }
}

/* -----------------------------------------------------------------------
 * uart_write / uart_read
 * ----------------------------------------------------------------------- */
void uart_write(const uint8_t *buf, size_t len)
{
    for (size_t i = 0; i < len; i++) {
        uart_putc(buf[i]);
    }
}

void uart_read(uint8_t *buf, size_t len)
{
    for (size_t i = 0; i < len; i++) {
        buf[i] = uart_getc();
    }
}

/* -----------------------------------------------------------------------
 * uart_rx_ready — non-blocking receive check
 * ----------------------------------------------------------------------- */
int uart_rx_ready(void)
{
    return (USART1_SR & USART_SR_RXNE) ? 1 : 0;
}

/* -----------------------------------------------------------------------
 * Hex print helpers
 * ----------------------------------------------------------------------- */
static const char hex_lut[] = "0123456789ABCDEF";

void uart_print_hex32(uint32_t val)
{
    for (int i = 7; i >= 0; i--) {
        uart_putc((uint8_t)hex_lut[(val >> (i * 4)) & 0xFU]);
    }
}

void uart_print_hex8(uint8_t val)
{
    uart_putc((uint8_t)hex_lut[(val >> 4) & 0xFU]);
    uart_putc((uint8_t)hex_lut[val & 0xFU]);
}
