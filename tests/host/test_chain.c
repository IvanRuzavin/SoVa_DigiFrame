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
#include "utf8_text.h"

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

static unsigned int count_color(uint16_t color, int x0, int y0, int x1, int y1)
{
    unsigned int n=0U;
    for (int y=y0;y<=y1;++y) for (int x=x0;x<=x1;++x)
        if (df64_test_desired((uint16_t)x,(uint16_t)y)==color) ++n;
    return n;
}
static void render_drained(const df64_time_t *c, const weather_data_t *w)
{
    assert(df64_render(c,w,NULL,false));
    drain();
}
/* Bedtime 22:00..07:00: both owls lie down in nightcaps (big: blue 0x349F,
 * small: violet 0xA2FD) and the z's (big: cyan 0x7E7F) rise one by one.
 * Below 5 C both wear scarves (big: aqua 0x07FF, small: rose 0xF810). */
static void test_owl_moods(void)
{
    df64_time_t c={0};
    weather_data_t w;
    int before;
    memset(&w,0,sizeof(w));
    w.valid=true; w.temperature_x10=120; w.weather_code=0;
    w.cloud_cover=0;
    c.valid=true; c.year=2026; c.month=12; c.day=14;
    df64_set_mode(DF64_CLOCK);

    c.hour=21; c.minute=59;
    render_drained(&c,&w);
    assert(count_color(0x349FU,0,20,31,44)==0U);       /* no nightcap */
    assert(count_color(0xA2FDU,22,20,63,44)==0U);
    assert(count_color(0xF8C3U,20,19,28,25)>10U);      /* heart between them */
    assert(count_color(0x07FFU,0,20,31,46)==0U);       /* 12 C: no scarf */
    assert(count_color(0xF810U,22,20,63,46)==0U);

    c.hour=22; c.minute=0; c.anim_ms=0U;               /* asleep, one z */
    render_drained(&c,&w);
    assert(count_color(0x349FU,0,20,31,44)>20U);
    assert(count_color(0xA2FDU,22,20,63,44)>15U);      /* the small one too */
    {
        unsigned int z1=count_color(0x7E7FU,0,18,40,44);
        c.anim_ms=2U*DF64_ZZZ_STEP_MS;                  /* three z's */
        before=write_calls;
        render_drained(&c,&w);
        assert(count_color(0x7E7FU,0,18,40,44)>z1);
        assert(write_calls-before<64);                  /* a few LEDs only */
    }
    c.hour=6; c.minute=59;
    render_drained(&c,&w);
    assert(count_color(0x349FU,0,20,31,44)>20U);
    c.hour=7; c.minute=0;                               /* awake again */
    render_drained(&c,&w);
    assert(count_color(0x349FU,0,20,31,44)==0U);

    w.temperature_x10=49;                               /* 4.9 C: scarf */
    render_drained(&c,&w);
    assert(count_color(0x07FFU,0,20,31,46)>10U);
    assert(count_color(0xF810U,22,20,63,46)>10U);
    c.hour=23;                                          /* asleep, still cold */
    render_drained(&c,&w);
    assert(count_color(0x07FFU,0,20,31,46)>5U);
    assert(count_color(0xF810U,22,20,63,46)>5U);
    w.temperature_x10=50;                               /* exactly 5 C: none */
    render_drained(&c,&w);
    assert(count_color(0xF810U,22,20,63,46)==0U);
    assert(count_color(0x07FFU,0,20,31,46)==0U);
    w.valid=false;                                      /* unknown: none */
    render_drained(&c,&w);
    assert(count_color(0x07FFU,0,20,31,46)==0U);
}
static void lit_rows(int *top, int *bottom)
{
    *top=-1; *bottom=-1;
    for (int y=0;y<64;++y) for (int x=0;x<64;++x)
        if (df64_test_desired((uint16_t)x,(uint16_t)y)!=0U) {
            if (*top<0) *top=y;
            *bottom=y;
        }
}
/* The message fills the frame from top to bottom, short ones in big
 * letters; it does not move. */
static void test_message_layout(void)
{
    df64_time_t c={0};
    int top, bottom, before;
    c.valid=true; c.year=2026; c.month=12; c.day=14; c.hour=12;
    df64_set_mode(DF64_MESSAGE);

    df64_set_message("HI");
    render_drained(&c,NULL);
    lit_rows(&top,&bottom);
    assert(top<=6 && bottom>=56);                       /* one huge line */

    df64_set_message("Hello from SoVa!");
    render_drained(&c,NULL);
    lit_rows(&top,&bottom);
    assert(top<=10 && bottom>=52);
    c.anim_ms=5000U;                                    /* static text */
    before=write_calls;
    render_drained(&c,NULL);
    assert(write_calls==before);

    df64_set_message("Don't forget to buy milk and bread on the way home today!");
    render_drained(&c,NULL);
    lit_rows(&top,&bottom);
    assert(top<=4 && bottom>=58);
    df64_set_message("1234567890123456789012345678901234567890123456789012345678901234");
    render_drained(&c,NULL);                            /* 64 chars still fit */
    lit_rows(&top,&bottom);
    assert(top>=0 && bottom<64);
}
/* Russian letters: each has its own glyph, and a line is measured in
 * characters, not in bytes. */
static void test_russian_message(void)
{
    static uint16_t seen[33][64][64];
    df64_time_t c={0};
    char text[2U*DF64_MESSAGE_MAX+1U];
    int top, bottom;
    c.valid=true; c.year=2026; c.month=12; c.day=14; c.hour=12;
    df64_set_mode(DF64_MESSAGE);
    for (int i=0;i<33;++i) {
        text[utf8_put(i<32 ? 0x430U+(uint32_t)i : 0x451U,text)]='\0';
        df64_set_message(text);
        render_drained(&c,NULL);
        lit_rows(&top,&bottom);
        assert(top>=0);
        for (int y=0;y<64;++y) for (int x=0;x<64;++x)
            seen[i][y][x]=df64_test_desired((uint16_t)x,(uint16_t)y);
        for (int j=0;j<i;++j) assert(memcmp(seen[i],seen[j],sizeof(seen[i]))!=0);
    }
    /* 64 letters without a space: all eight lines are used. */
    for (unsigned int i=0U;i<DF64_MESSAGE_MAX;++i) memcpy(text+2U*i,"\320\226",2U);
    text[2U*DF64_MESSAGE_MAX]='\0';
    df64_set_message(text);
    render_drained(&c,NULL);
    lit_rows(&top,&bottom);
    assert(top<=4 && bottom>=56);
}
/* Every picture draws something, and its animation steps stay small. */
static void test_pictures(void)
{
    df64_time_t c={0};
    c.valid=true; c.year=2026; c.month=12; c.day=14; c.hour=12;
    df64_set_mode(DF64_PICTURE);
    for (int p=0;p<(int)DF64_PICTURE_COUNT;++p) {
        int top, bottom, before;
        uint32_t ms;
        df64_set_picture((df64_picture_t)p);
        c.anim_ms=DF64_HEART_BEAT_MS/2U;
        render_drained(&c,NULL);
        lit_rows(&top,&bottom);
        assert(top>=0 && bottom-top>30);
        for (ms=0U; ms<3000U; ms+=100U) {
            c.anim_ms=DF64_HEART_BEAT_MS/2U+ms;
            before=write_calls;
            render_drained(&c,NULL);
            assert(write_calls-before<200);
        }
    }
    /* The heart beats: its size changes with the beat. */
    df64_set_picture(DF64_PIC_HEART);
    c.anim_ms=DF64_HEART_BEAT_MS/2U;
    render_drained(&c,NULL);
    {
        unsigned int rest=count_color(0xF8C3U,0,0,63,63)+count_color(0x9861U,0,0,63,63);
        c.anim_ms=DF64_HEART_BEAT_MS;
        render_drained(&c,NULL);
        assert(count_color(0xF8C3U,0,0,63,63)+count_color(0x9861U,0,0,63,63)>rest+60U);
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
        df64_set_mode(DF64_MESSAGE);                 /* static, no scrolling */
        assert(df64_frame_period_ms() == 40U);
        df64_set_mode(DF64_CELEBRATION);
        assert(df64_frame_period_ms() == 120U);
        df64_set_picture(DF64_PIC_STARS);
        assert(df64_get_picture() == DF64_PIC_STARS);
        df64_set_picture(DF64_PICTURE_COUNT);        /* ignored */
        assert(df64_get_picture() == DF64_PIC_STARS);
        assert(strcmp(df64_picture_name(DF64_PIC_HEART), "heart") == 0);
        assert(df64_picture_name(DF64_PICTURE_COUNT) == NULL);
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
        c.hour=21; c.minute=30;                  /* awake: not bedtime yet */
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
    test_owl_moods();
    test_message_layout();
    test_russian_message();
    test_pictures();
    printf("PASS: single FT900, 4S pattern, configurable 4-panel position/rotation, brightness + 21:00/07:00 schedule, dirty cache, time-based animation, two owls sleeping + scarves, full-screen message, Russian letters, pictures, RDY recovery (%d SPI pixels)\n",write_calls);
    return 0;
}
