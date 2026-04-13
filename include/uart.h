#ifndef UART_H
#define UART_H

#include <stdint.h>
#include <stddef.h>

/*
 * uart.h — Polling UART driver for STM32F4 USART1
 *
 * Hardware: STM32F407  USART1 (PA9=TX, PA10=RX), AF7
 * QEMU:     netduinoplus2 maps USART1 to serial0 (stdio)
 * Default:  115200 baud, 8N1, no interrupts, no DMA
 *
 * Direct register access only — no HAL, no CMSIS.
 */

/* Initialise USART1.
 *   apb2_hz  : APB2 bus clock in Hz (USART1 is on APB2).
 *              At HSI 16 MHz with no APB2 prescaler: pass 16000000.
 *   baud     : desired baud rate (e.g. 115200).
 */
void uart_init(uint32_t apb2_hz, uint32_t baud);

/* Transmit one byte — blocks until TXE=1. */
void uart_putc(uint8_t c);

/* Receive one byte — blocks until RXNE=1. */
uint8_t uart_getc(void);

/* Transmit a NUL-terminated string ('\n' is expanded to '\r\n'). */
void uart_puts(const char *s);

/* Transmit exactly len bytes from buf. */
void uart_write(const uint8_t *buf, size_t len);

/* Receive exactly len bytes into buf. */
void uart_read(uint8_t *buf, size_t len);

/* Non-blocking: 1 if a received byte is waiting, 0 otherwise. */
int uart_rx_ready(void);

/* Print a 32-bit value as 8 uppercase hex digits (no "0x" prefix). */
void uart_print_hex32(uint32_t val);

/* Print a byte as 2 uppercase hex digits. */
void uart_print_hex8(uint8_t val);

#endif /* UART_H */
