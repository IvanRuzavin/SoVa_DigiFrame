/*
 * WiFi ESP Click (ESP-WROOM-02) UART transport for Zephyr.
 *
 * On the NECTO build the UART ring was 610 bytes and the AT code had to
 * drain it while it was still sending a request. Here the RX interrupt
 * moves bytes into an 8 KB ring, so a whole HTTPS response fits.
 */
#include "esp_uart.h"

#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/uart.h>
#include <zephyr/sys/ring_buffer.h>
#include <zephyr/logging/log.h>

LOG_MODULE_REGISTER(esp_uart, LOG_LEVEL_INF);

#define USER_NODE DT_PATH(zephyr_user)

static const struct device *const uart = DEVICE_DT_GET(DT_CHOSEN(sova_esp_uart));
static const struct gpio_dt_spec pin_rst = GPIO_DT_SPEC_GET(USER_NODE, esp_rst_gpios);
static const struct gpio_dt_spec pin_en  = GPIO_DT_SPEC_GET(USER_NODE, esp_en_gpios);

RING_BUF_DECLARE(rx_ring, 8192);
static volatile uint32_t overruns;

static void uart_isr(const struct device *dev, void *user_data)
{
    uint8_t chunk[64];
    ARG_UNUSED(user_data);

    /* uart_irq_update() returns void since Zephyr 4.x. */
    uart_irq_update(dev);
    while (uart_irq_is_pending(dev)) {
        if (!uart_irq_rx_ready(dev)) {
            break;
        }
        int n = uart_fifo_read(dev, chunk, sizeof(chunk));
        if (n > 0) {
            uint32_t put = ring_buf_put(&rx_ring, chunk, (uint32_t)n);
            overruns += (uint32_t)n - put;
        }
    }
}

bool esp_uart_init(void)
{
    if (!device_is_ready(uart) || !gpio_is_ready_dt(&pin_rst) ||
        !gpio_is_ready_dt(&pin_en)) {
        LOG_ERR("UART7 or WiFi ESP pins not ready (check SW4-3/SW4-4)");
        return false;
    }
    (void)gpio_pin_configure_dt(&pin_rst, GPIO_OUTPUT_LOW);
    (void)gpio_pin_configure_dt(&pin_en, GPIO_OUTPUT_LOW);

    uart_irq_rx_disable(uart);
    uart_irq_tx_disable(uart);
    if (uart_irq_callback_user_data_set(uart, uart_isr, NULL) != 0) {
        LOG_ERR("UART7 has no interrupt-driven API");
        return false;
    }
    uart_irq_rx_enable(uart);
    return true;
}

void esp_uart_power_cycle(void)
{
    gpio_pin_set_dt(&pin_rst, 0);
    gpio_pin_set_dt(&pin_en, 1);
    k_msleep(100);
    gpio_pin_set_dt(&pin_rst, 1);
    /* ESP8266 prints its boot ROM banner at 74880 baud, then "ready". */
    k_msleep(1500);
    esp_uart_clear();
}

void esp_uart_write(const char *data, size_t len)
{
    for (size_t i = 0; i < len; ++i) {
        uart_poll_out(uart, (unsigned char)data[i]);
    }
}

int32_t esp_uart_read(char *buf, size_t max)
{
    return (int32_t)ring_buf_get(&rx_ring, (uint8_t *)buf, (uint32_t)max);
}

void esp_uart_clear(void)
{
    unsigned int key = irq_lock();
    ring_buf_reset(&rx_ring);
    irq_unlock(key);
}

uint32_t esp_uart_overruns(void)
{
    return overruns;
}
