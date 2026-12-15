/*
 * Matrix RGB Click (FT900) driver for Zephyr.
 *
 * Based on the MikroE Click.MatrixRgb driver:
 *   Copyright (C) 2026 MikroElektronika d.o.o. -- MIT licence (see NOTICE).
 * Ported to Zephyr's SPI and GPIO APIs for SoVa DigiFrame.
 *
 * CS is a plain GPIO so a command (2 or 5 bytes) and the 8 KB image stream
 * of fill_screen each stay inside one CS-low window, as the FT900 expects.
 */
#include "matrixrgb.h"

#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/spi.h>
#include <zephyr/logging/log.h>

LOG_MODULE_REGISTER(matrixrgb, LOG_LEVEL_INF);

#define CMD_POWER       0x01U
#define CMD_BRIGHTNESS  0x02U
#define CMD_LOAD_IMG    0x03U
#define CMD_LOAD_PIX    0x04U
#define CMD_PAN_SETUP   0x10U

#define USER_NODE DT_PATH(zephyr_user)

static const struct device *const spi_dev = DEVICE_DT_GET(DT_CHOSEN(sova_matrix_spi));
static const struct gpio_dt_spec pin_cs  = GPIO_DT_SPEC_GET(USER_NODE, matrix_cs_gpios);
static const struct gpio_dt_spec pin_rst = GPIO_DT_SPEC_GET(USER_NODE, matrix_rst_gpios);
static const struct gpio_dt_spec pin_slp = GPIO_DT_SPEC_GET(USER_NODE, matrix_slp_gpios);
static const struct gpio_dt_spec pin_rdy = GPIO_DT_SPEC_GET(USER_NODE, matrix_rdy_gpios);

static struct spi_config spi_cfg;

static void apply_spi_config(uint32_t hz)
{
    spi_cfg.frequency = hz;
    /* Mode 0, MSB first, 8-bit words; CS handled by cs_select(). */
    spi_cfg.operation = SPI_OP_MODE_MASTER | SPI_TRANSFER_MSB | SPI_WORD_SET(8);
    spi_cfg.slave = 0;
}

static int spi_tx(const uint8_t *buf, size_t len)
{
    const struct spi_buf b = { .buf = (void *)buf, .len = len };
    const struct spi_buf_set set = { .buffers = &b, .count = 1 };
    return spi_write(spi_dev, &spi_cfg, &set);
}

static inline void cs_select(void)   { gpio_pin_set_dt(&pin_cs, 1); }
static inline void cs_deselect(void) { gpio_pin_set_dt(&pin_cs, 0); }

static void pause_us(uint32_t us)
{
    if (us >= 1000U) {
        k_usleep((int32_t)us);    /* let other threads run */
    } else if (us > 0U) {
        k_busy_wait(us);
    }
}

/* RDY (mikroBUS INT) is high while the FT900 can take a command. Never
 * wait forever: a reset, stall or wiring fault must not hang the thread. */
static uint8_t wait_ready(matrixrgb_t *ctx)
{
    int64_t deadline = k_uptime_get() + MATRIXRGB_RDY_TIMEOUT_MS;
    unsigned int spins = 0U;
    while (gpio_pin_get_dt(&pin_rdy) != 1) {
        if (k_uptime_get() >= deadline) {
            ctx->communication_error = 1U;
            ++ctx->ready_timeout_count;
            return 0U;
        }
        /* Spin briefly (RDY usually returns within microseconds), then
         * sleep so a stalled FT900 does not burn the CPU. */
        if (++spins < 20U) {
            k_busy_wait(10);
        } else {
            k_usleep(100);
        }
    }
    return 1U;
}

/* After a command: wait until the FT900 drops RDY, i.e. has taken it.
 * Bounded by pixel_gap_us; if RDY never drops in that time the command
 * was quick or missed, and the next wait_ready() still protects it. */
/* 1: wait for RDY to drop after each command. 0: fixed pause of
 * pixel_gap_us instead (the NECTO behaviour). A variable, so it can be
 * flipped from the debugger to compare both on the same firmware. */
volatile uint8_t matrixrgb_handshake = 1U;

static void wait_taken(matrixrgb_t *ctx)
{
    if (!matrixrgb_handshake) {
        pause_us(ctx->pixel_gap_us);
        return;
    }
    const uint32_t start = k_cycle_get_32();
    const uint32_t limit = k_us_to_cyc_ceil32(ctx->pixel_gap_us);
    uint32_t spent;

    while (gpio_pin_get_dt(&pin_rdy) == 1) {
        if (k_cycle_get_32() - start >= limit) {
            ++ctx->busy_missed;
            return;
        }
        k_busy_wait(2);
    }
    spent = k_cyc_to_us_ceil32(k_cycle_get_32() - start);
    if (spent > ctx->busy_max_us) {
        ctx->busy_max_us = spent;
    }
    ++ctx->busy_seen;
}

static void send_command(matrixrgb_t *ctx, uint8_t cmd, uint8_t arg)
{
    uint8_t tx[2] = { cmd, arg };
    if (!wait_ready(ctx)) {
        return;
    }
    cs_select();
    (void)spi_tx(tx, sizeof(tx));
    cs_deselect();
    wait_taken(ctx);
}

void matrixrgb_cfg_setup(matrixrgb_cfg_t *cfg)
{
    cfg->spi_speed = 100000U;
    cfg->pixel_gap_us = 10000U;
}

uint8_t matrixrgb_init(matrixrgb_t *ctx, const matrixrgb_cfg_t *cfg)
{
    ctx->communication_error = 0U;
    ctx->ready_timeout_count = 0U;
    ctx->busy_seen = 0U;
    ctx->busy_missed = 0U;
    ctx->busy_max_us = 0U;

    if (!device_is_ready(spi_dev) || !gpio_is_ready_dt(&pin_cs) ||
        !gpio_is_ready_dt(&pin_rst) || !gpio_is_ready_dt(&pin_slp) ||
        !gpio_is_ready_dt(&pin_rdy)) {
        LOG_ERR("SPI or GPIO not ready (check the overlay and SW4-3/SW4-4)");
        return MATRIXRGB_INIT_ERROR;
    }
    if (gpio_pin_configure_dt(&pin_cs, GPIO_OUTPUT_INACTIVE) ||
        gpio_pin_configure_dt(&pin_rst, GPIO_OUTPUT_HIGH) ||
        /* SLP is on the mikroBUS PWM pin: the FT900 sleeps if it is low. */
        gpio_pin_configure_dt(&pin_slp, GPIO_OUTPUT_HIGH) ||
        gpio_pin_configure_dt(&pin_rdy, GPIO_INPUT)) {
        return MATRIXRGB_INIT_ERROR;
    }
    matrixrgb_set_pacing(ctx, cfg->spi_speed, cfg->pixel_gap_us);
    return MATRIXRGB_OK;
}

void matrixrgb_set_pacing(matrixrgb_t *ctx, uint32_t spi_hz, uint32_t pixel_gap_us)
{
    ctx->spi_hz = spi_hz;
    ctx->pixel_gap_us = pixel_gap_us;
    apply_spi_config(spi_hz);
    LOG_INF("FT900 pacing: SPI %u Hz, up to %u us for RDY to drop",
            (unsigned)spi_hz, (unsigned)pixel_gap_us);
}

void matrixrgb_device_reset(matrixrgb_t *ctx)
{
    ARG_UNUSED(ctx);
    gpio_pin_set_dt(&pin_slp, 1);
    gpio_pin_set_dt(&pin_rst, 1);
    k_msleep(100);
    gpio_pin_set_dt(&pin_rst, 0);
    k_msleep(100);
    gpio_pin_set_dt(&pin_rst, 1);
    k_msleep(100);
}

static uint8_t pattern_geometry(matrixrgb_t *ctx, uint8_t pattern)
{
    static const uint16_t dims[8][2] = {
        {32, 32}, {64, 32}, {32, 64}, {96, 32},
        {32, 96}, {128, 32}, {32, 128}, {64, 64},
    };
    if (pattern > 15U) {
        return 1U;
    }
    ctx->device_pixel.pixel_width = dims[pattern / 2U][0];
    ctx->device_pixel.pixel_height = dims[pattern / 2U][1];
    ctx->device_pixel.ram_size =
        (uint16_t)(ctx->device_pixel.pixel_width * ctx->device_pixel.pixel_height);
    return 0U;
}

void matrixrgb_pattern_settings(matrixrgb_t *ctx, uint8_t pattern, uint16_t delay_us)
{
    if (pattern_geometry(ctx, pattern) == 0U) {
        send_command(ctx, CMD_PAN_SETUP, pattern);
    }
    ctx->device_pattern_delay = delay_us;
}

void matrixrgb_set_power(matrixrgb_t *ctx, uint8_t state)
{
    send_command(ctx, CMD_POWER, state);
}

void matrixrgb_set_brightness(matrixrgb_t *ctx, uint8_t brightness)
{
    send_command(ctx, CMD_BRIGHTNESS, brightness);
}

uint8_t matrixrgb_write_pixel(matrixrgb_t *ctx, uint16_t x, uint16_t y, uint16_t color)
{
    uint8_t tx[5];
    uint16_t pos;

    if (x >= ctx->device_pixel.pixel_width || y >= ctx->device_pixel.pixel_height) {
        return 1U;
    }
    pos = (uint16_t)(y * ctx->device_pixel.pixel_width + x);
    tx[0] = CMD_LOAD_PIX;
    tx[1] = (uint8_t)color;
    tx[2] = (uint8_t)(color >> 8);
    tx[3] = (uint8_t)pos;
    tx[4] = (uint8_t)(pos >> 8);

    if (!wait_ready(ctx)) {
        return MATRIXRGB_ERR_NOT_READY;
    }
    /* One continuous 5-byte transfer with CS held low. */
    cs_select();
    (void)spi_tx(tx, sizeof(tx));
    cs_deselect();
    wait_taken(ctx);
    return MATRIXRGB_OK;
}

void matrixrgb_fill_screen(matrixrgb_t *ctx, uint16_t color)
{
    const uint8_t cmd = CMD_LOAD_IMG;
    uint8_t px[2] = { (uint8_t)color, (uint8_t)(color >> 8) };
    uint16_t pos;

    if (!wait_ready(ctx)) {
        return;
    }
    cs_select();
    (void)spi_tx(&cmd, 1);
    for (pos = 0; pos < ctx->device_pixel.ram_size; ++pos) {
        (void)spi_tx(px, sizeof(px));
        /* The NECTO driver paused 1 ms per pixel here (4 s for 64x64).
         * Scale it with the configured pixel pause, never below 100 us. */
        pause_us(ctx->pixel_gap_us >= 10000U ? 1000U :
                 (ctx->pixel_gap_us / 10U < 100U ? 100U : ctx->pixel_gap_us / 10U));
    }
    cs_deselect();
    k_msleep(1);
}
