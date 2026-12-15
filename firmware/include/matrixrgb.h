/*
 * Matrix RGB Click (FT900 HUB75 controller) on Zephyr.
 *
 * Port of the MikroE Click.MatrixRgb driver (MIT, (C) MikroElektronika)
 * with the fixes the NECTO DigiFrame needed: one 5-byte SPI transfer per
 * pixel, an RDY timeout instead of an endless wait, and SLP held high.
 * Pins come from the devicetree (zephyr,user).
 *
 * Handshake: RDY is high while the FT900 can take a command. After each
 * command the driver waits until RDY drops (the FT900 has taken it), then
 * waits for RDY to rise before the next one. Checking RDY too early, while
 * it is still high from before, sends the next command into a busy FT900,
 * which loses bytes and stalls.
 */
#ifndef SOVA_MATRIXRGB_H
#define SOVA_MATRIXRGB_H

#include <stdint.h>

#define MATRIXRGB_OK             0x00U
#define MATRIXRGB_INIT_ERROR     0xFFU
#define MATRIXRGB_ERR_NOT_READY  0x02U

/* RDY must go high within this time or the command is abandoned. */
#define MATRIXRGB_RDY_TIMEOUT_MS 500U

/* FT900 firmware panel patterns: 4S = four panels in a 2x2 square. */
#define MATRIXRGB_PATTERN_1_MAP_5MM  0x00U
#define MATRIXRGB_PATTERN_1_MAP_6MM  0x01U
#define MATRIXRGB_PATTERN_4S_MAP_5MM 0x0EU
#define MATRIXRGB_PATTERN_4S_MAP_6MM 0x0FU

typedef struct {
    uint16_t pixel_width;
    uint16_t pixel_height;
    uint16_t ram_size;
} matrixrgb_pixel_t;

typedef struct {
    matrixrgb_pixel_t device_pixel;
    uint16_t device_pattern_delay;
    uint8_t communication_error;   /* set by an RDY timeout */
    uint32_t ready_timeout_count;
    uint32_t spi_hz;
    uint32_t pixel_gap_us;         /* longest wait for RDY to drop */
    uint32_t busy_seen;            /* commands where RDY dropped */
    uint32_t busy_missed;          /* commands where it did not, in time */
    uint32_t busy_max_us;          /* slowest RDY drop seen */
} matrixrgb_t;

typedef struct {
    uint32_t spi_speed;     /* Hz */
    uint32_t pixel_gap_us;  /* longest wait for RDY to drop after a command */
} matrixrgb_cfg_t;

void matrixrgb_cfg_setup(matrixrgb_cfg_t *cfg);
uint8_t matrixrgb_init(matrixrgb_t *ctx, const matrixrgb_cfg_t *cfg);
void matrixrgb_set_pacing(matrixrgb_t *ctx, uint32_t spi_hz, uint32_t pixel_gap_us);
void matrixrgb_device_reset(matrixrgb_t *ctx);
void matrixrgb_pattern_settings(matrixrgb_t *ctx, uint8_t pattern, uint16_t delay_us);
void matrixrgb_set_power(matrixrgb_t *ctx, uint8_t state);
void matrixrgb_set_brightness(matrixrgb_t *ctx, uint8_t brightness);
void matrixrgb_fill_screen(matrixrgb_t *ctx, uint16_t color);
uint8_t matrixrgb_write_pixel(matrixrgb_t *ctx, uint16_t x, uint16_t y, uint16_t color);

#endif
