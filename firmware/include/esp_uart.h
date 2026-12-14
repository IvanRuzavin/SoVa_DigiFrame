/*
 * WiFi ESP Click transport: SCI7 UART with an interrupt-fed receive ring,
 * plus the module's reset and enable pins. Replaces the NECTO wifiesp driver.
 */
#ifndef SOVA_ESP_UART_H
#define SOVA_ESP_UART_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

bool esp_uart_init(void);
/* Pulse reset with EN high and wait for the module to boot. */
void esp_uart_power_cycle(void);
void esp_uart_write(const char *data, size_t len);
/* Non-blocking: copies up to max bytes already received, returns count. */
int32_t esp_uart_read(char *buf, size_t max);
/* Drop everything received so far. */
void esp_uart_clear(void);
/* Bytes lost because the ring was full (diagnostic). */
uint32_t esp_uart_overruns(void);

#endif
