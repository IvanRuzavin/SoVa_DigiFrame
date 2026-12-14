/* Minimal FT900 mock for tests that only need df64_* to work. */
#include <string.h>
#include "matrixrgb.h"

void matrixrgb_cfg_setup(matrixrgb_cfg_t *cfg) { memset(cfg, 0, sizeof(*cfg)); }
uint8_t matrixrgb_init(matrixrgb_t *ctx, const matrixrgb_cfg_t *cfg)
{
    (void)cfg;
    memset(ctx, 0, sizeof(*ctx));
    return MATRIXRGB_OK;
}
void matrixrgb_set_pacing(matrixrgb_t *ctx, uint32_t hz, uint32_t gap)
{
    (void)ctx; (void)hz; (void)gap;
}
void matrixrgb_device_reset(matrixrgb_t *ctx) { (void)ctx; }
void matrixrgb_pattern_settings(matrixrgb_t *ctx, uint8_t pattern, uint16_t delay)
{
    (void)pattern; (void)delay;
    ctx->device_pixel.pixel_width = 64U;
    ctx->device_pixel.pixel_height = 64U;
    ctx->device_pixel.ram_size = 4096U;
}
void matrixrgb_set_power(matrixrgb_t *ctx, uint8_t s) { (void)ctx; (void)s; }
void matrixrgb_set_brightness(matrixrgb_t *ctx, uint8_t b) { (void)ctx; (void)b; }
void matrixrgb_fill_screen(matrixrgb_t *ctx, uint16_t c) { (void)ctx; (void)c; }
uint8_t matrixrgb_write_pixel(matrixrgb_t *ctx, uint16_t x, uint16_t y, uint16_t c)
{
    (void)ctx; (void)x; (void)y; (void)c;
    return MATRIXRGB_OK;
}
