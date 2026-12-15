/* Compile the real firmware/src/digiframe64.c against a mocked FT900. */
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include "df_platform.h"
#include "matrixrgb.h"
#include "digiframe64.h"
#include "app_config.h"

static int cfg_calls, init_calls, setup_calls, reset_calls, fill_calls;
static int write_calls, brightness_calls, failed_once;
static bool inject_failure;
static uint8_t last_pattern;
static uint32_t last_spi_hz, last_gap_us;
static uint16_t physical[64][64];

void matrixrgb_cfg_setup(matrixrgb_cfg_t *cfg)
{
    memset(cfg,0,sizeof(*cfg));
    ++cfg_calls;
}
uint8_t matrixrgb_init(matrixrgb_t *ctx,const matrixrgb_cfg_t *cfg)
{
    ++init_calls;
    memset(ctx,0,sizeof(*ctx));
    last_spi_hz=cfg->spi_speed;
    last_gap_us=cfg->pixel_gap_us;
    return MATRIXRGB_OK;
}
void matrixrgb_set_pacing(matrixrgb_t *ctx,uint32_t spi_hz,uint32_t gap_us)
{
    (void)ctx;
    last_spi_hz=spi_hz;
    last_gap_us=gap_us;
}
void matrixrgb_device_reset(matrixrgb_t *ctx)
{
    (void)ctx;
    ++reset_calls;
}
void matrixrgb_pattern_settings(matrixrgb_t *ctx,uint8_t pattern,uint16_t delay)
{
    ++setup_calls;
    assert(delay==1000U);
    last_pattern=pattern;
    ctx->device_pixel.pixel_width=64U;
    ctx->device_pixel.pixel_height=64U;
    ctx->device_pixel.ram_size=4096U;
}
void matrixrgb_set_power(matrixrgb_t *ctx,uint8_t state)
{
    (void)ctx; assert(state==1);
}
void matrixrgb_set_brightness(matrixrgb_t *ctx,uint8_t level)
{
    (void)ctx; (void)level;
    ++brightness_calls;
}
void matrixrgb_fill_screen(matrixrgb_t *ctx,uint16_t color)
{
    (void)ctx;
    ++fill_calls;
    for (int y=0;y<64;++y) for (int x=0;x<64;++x) physical[y][x]=color;
}
uint8_t matrixrgb_write_pixel(matrixrgb_t *ctx,uint16_t x,uint16_t y,uint16_t color)
{
    assert(x<64U && y<64U);
    if (inject_failure && !failed_once) {
        failed_once=1;
        ++ctx->ready_timeout_count;
        ctx->communication_error=1U;
        return MATRIXRGB_ERR_NOT_READY;
    }
    ++write_calls;
    physical[y][x]=color;
    return MATRIXRGB_OK;
}

static void drain(void)
{
    unsigned calls=0;
    while (df64_busy()) {
        df64_service(8U);
        assert(++calls<10000U);
    }
}

int main(void)
{
    uint32_t pixel_count;
    df64_time_t t={0};
    assert(df64_init());
    assert(cfg_calls==1 && init_calls==1 && reset_calls==1);
    assert(setup_calls==1 && fill_calls==1);
    assert(last_spi_hz==DF_FAST_SPI_HZ && last_gap_us==DF_FAST_GAP_US);
    assert(!df64_safe_pacing());
    assert(last_pattern==MATRIXRGB_PATTERN_4S_MAP_6MM);

    df64_set_mode(DF64_GEOMETRY);
    assert(df64_render(&t,NULL,NULL,false));
    assert(df64_busy());
    drain();
    assert(df64_completed_canvases==1U);
    assert(df64_pixels_sent>0U);
    /* Geometry and panel corner markers stay logically upright even when
     * the SPI writes land in different native FT900 memory quadrants. */
    {
        bool seen[64][64] = {{false}};
        for (int y=0;y<64;++y) for (int x=0;x<64;++x) {
            uint16_t native_x=65535U, native_y=65535U;
            df64_test_map((uint16_t)x,(uint16_t)y,&native_x,&native_y);
            assert(native_x<64 && native_y<64);
            assert(!seen[native_y][native_x]); /* bijective */
            seen[native_y][native_x] = true;
            assert(physical[native_y][native_x] ==
                   df64_test_desired((uint16_t)x,(uint16_t)y));
            assert(df64_test_shown((uint16_t)x,(uint16_t)y) ==
                   df64_test_desired((uint16_t)x,(uint16_t)y));
        }
        for (int y=0;y<64;++y) for (int x=0;x<64;++x)
            assert(seen[y][x]);
    }
    /* Explicit hardware pixel anchors independently validate both quadrant
     * reordering and the two inverse-180-degree XY transformations. */
#if DF64_TOP_LEFT_PANEL == 2U && DF64_TOP_RIGHT_PANEL == 1U && \
    DF64_BOTTOM_LEFT_PANEL == 4U && DF64_BOTTOM_RIGHT_PANEL == 3U && \
    DF64_P1_ROTATION == 180U && DF64_P2_ROTATION == 180U && \
    DF64_P3_ROTATION == 0U && DF64_P4_ROTATION == 0U && \
    DF64_P1_FT900_SLOT == 1U && DF64_P2_FT900_SLOT == 2U && \
    DF64_P3_FT900_SLOT == 3U && DF64_P4_FT900_SLOT == 4U
    {
        const uint16_t samples[][4] = {
            {0U,0U,31U,63U}, {31U,0U,0U,63U},
            {32U,0U,63U,63U}, {63U,0U,32U,63U},
            {0U,31U,31U,32U}, {32U,31U,63U,32U},
            {0U,32U,0U,0U}, {31U,63U,31U,31U},
            {32U,32U,32U,0U}, {63U,63U,63U,31U},
            {10U,5U,21U,58U}, {50U,7U,45U,56U}
        };
        for (unsigned int i=0U;i<sizeof(samples)/sizeof(samples[0]);++i) {
            uint16_t hx=65535U,hy=65535U;
            df64_test_map(samples[i][0],samples[i][1],&hx,&hy);
            assert(hx==samples[i][2] && hy==samples[i][3]);
        }
    }
#endif

    /* Refreshing an unchanged image must not resend any pixels. */
    pixel_count=df64_pixels_sent;
    assert(df64_render(&t,NULL,NULL,false));
    drain();
    assert(pixel_count==df64_pixels_sent);
    df64_set_brightness_percent(50);
    df64_service(1U);
    assert(brightness_calls==2);

    /* Fail a command on a changed pixel; the next pass resets the single
     * controller, clears its entire hardware RAM and fully redraws. */
    df64_set_mode(DF64_MESSAGE);
    inject_failure=true;
    assert(df64_render(&t,NULL,NULL,false));
    df64_service(200U);
    assert(failed_once && df64_ready_timeouts==1U);
    assert(df64_failed_x<64 && df64_failed_y<64);
    drain();
    assert(df64_recovery_attempts==1U);
    assert(reset_calls==2 && fill_calls==2 && setup_calls==2);
    for (int y=0;y<64;++y) for (int x=0;x<64;++x) {
        uint16_t hx=65535U, hy=65535U;
        df64_test_map((uint16_t)x,(uint16_t)y,&hx,&hy);
        assert(physical[hy][hx]==df64_test_desired((uint16_t)x,(uint16_t)y));
    }
    /* One recovery is not enough to give up on the fast pacing. */
    assert(!df64_safe_pacing());

    /* Thread-safe setters and getters used by Telegram and the app. */
    {
        char msg[DF64_MESSAGE_MAX + 1U];
        df64_set_message("hello sova");
        df64_get_message(msg, sizeof(msg));
        assert(strcmp(msg, "HELLO SOVA") == 0);
        df64_set_mode(DF64_WEATHER);
        assert(df64_get_mode() == DF64_WEATHER);
        df64_set_mode((df64_mode_t)42);
        assert(df64_get_mode() == DF64_WEATHER);
        assert(df64_frame_period_ms() == 40U);
        df64_set_mode(DF64_MESSAGE);
        assert(df64_frame_period_ms() == 120U);
    }

    /* Brightness schedule: day level until 21:00, night level until 07:00.
     * A manual setting holds until the next switch, then it is cleared. */
    {
        df64_time_t c={0};
        c.valid=true; c.year=2026; c.month=12; c.day=14;
        c.hour=20; c.minute=59;
        df64_set_brightness_percent(100);  /* undo the 50 % set above */
        assert(df64_render(&c,NULL,NULL,false)); drain();
        assert(df64_get_brightness_level()==DF64_DAY_BRIGHTNESS);
        df64_set_brightness_percent(50);
        assert(df64_render(&c,NULL,NULL,false)); drain();
        assert(df64_get_brightness_percent()==50U);
        c.hour=21; c.minute=0;
        assert(df64_render(&c,NULL,NULL,false)); drain();
        assert(df64_get_brightness_percent()==DF64_BRIGHTNESS_PERCENT);
        assert(df64_get_brightness_level()==DF64_NIGHT_BRIGHTNESS);
        c.hour=6; c.minute=59;
        assert(df64_render(&c,NULL,NULL,false)); drain();
        assert(df64_get_brightness_level()==DF64_NIGHT_BRIGHTNESS);
        c.hour=7; c.minute=0;
        assert(df64_render(&c,NULL,NULL,false)); drain();
        assert(df64_get_brightness_level()==DF64_DAY_BRIGHTNESS);
    }
    /* Ambient animation follows the animation clock, not the frame count:
     * redrawing at the same moment sends nothing, a later moment (owl
     * blink over) changes a few pixels only. */
    {
        df64_time_t c={0};
        int before, step;
        c.valid=true; c.year=2026; c.month=12; c.day=14;
        c.hour=23; c.minute=0;
        df64_set_mode(DF64_CLOCK);
        c.anim_ms=DF64_OWL_BLINK_MS+10U;         /* eyes open */
        assert(df64_render(&c,NULL,NULL,false)); drain();
        before=write_calls;
        assert(df64_render(&c,NULL,NULL,false)); drain();
        assert(write_calls==before);
        c.anim_ms=0U;                            /* mid-blink */
        assert(df64_render(&c,NULL,NULL,false)); drain();
        step=write_calls-before;
        assert(step>0 && step<64);
    }
    printf("PASS: single FT900, 4S pattern, configurable 4-panel position/rotation, brightness + 21:00/07:00 schedule, dirty cache, time-based animation, RDY recovery (%d SPI pixels)\n",write_calls);
    return 0;
}
