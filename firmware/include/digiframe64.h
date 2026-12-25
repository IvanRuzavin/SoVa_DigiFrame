#ifndef NECTO_DIGIFRAME64_H
#define NECTO_DIGIFRAME64_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "weather_data.h"

#define DF64_W 64U
#define DF64_H 64U
#define DF64_PANEL_COUNT 4U       /* Four physical LED panels. */
#define DF64_CONTROLLER_COUNT 1U  /* One FT900 Matrix RGB Click (shield socket 2). */

/* One 64x64 logical image, four physical 32x32 panels and one FT900.
 * Each panel's position and rotation are configured in app_config.h.
 * Default front view: P2 inverted | P1 inverted
 *                     P4 upright  | P3 upright
 * Panel-to-FT900-slot assignments can be configured independently when
 * the electrical HUB75 chain order changes. Only transmitted coordinates
 * are remapped; the renderer maintains ordinary 64x64 logical XY. */
typedef enum {
    DF64_CLOCK = 0, DF64_WEATHER, DF64_AIR,
    DF64_MESSAGE, DF64_CELEBRATION, DF64_PICTURE, DF64_GEOMETRY
} df64_mode_t;

/* Pictures for DF64_PICTURE (the number is what Telegram and the app send). */
typedef enum {
    DF64_PIC_HEART = 0,   /* a beating heart */
    DF64_PIC_OWLS,        /* two owls on a branch, a heart above them */
    DF64_PIC_FLOWERS,     /* flowers, a butterfly and the sun */
    DF64_PIC_RAINBOW,     /* a rainbow between two clouds */
    DF64_PIC_STARS,       /* moon, twinkling stars, a shooting star */
    DF64_PICTURE_COUNT
} df64_picture_t;

typedef struct {
    bool valid;
    int year, month, day, weekday;
    int hour, minute, second;
    /* Milliseconds since boot. Drives the decorative animation, so it
     * runs at a steady speed and also before the time is known. */
    uint32_t anim_ms;
} df64_time_t;

/* Messages are UTF-8: Latin and Russian letters, digits, punctuation. */
#define DF64_MESSAGE_MAX 64U                       /* characters */
#define DF64_MESSAGE_BYTES (2U * DF64_MESSAGE_MAX)  /* UTF-8, without the 0 */

/* Thread safe: the network thread (Telegram, SoVa app) calls these while
 * the display thread renders. */
void df64_set_mode(df64_mode_t mode);
df64_mode_t df64_get_mode(void);
void df64_set_message(const char *message);
void df64_get_message(char *out, size_t capacity);
void df64_set_picture(df64_picture_t picture);   /* out of range: ignored */
df64_picture_t df64_get_picture(void);
/* Lower-case name ("heart", "owls", ...), NULL when out of range. Inline,
 * so the network core (which has no renderer) can use it too. */
static inline const char *df64_picture_name(df64_picture_t picture)
{
    static const char *const names[DF64_PICTURE_COUNT] = {
        "heart", "owls", "flowers", "rainbow", "stars"
    };
    return (unsigned int)picture < (unsigned int)DF64_PICTURE_COUNT ?
           names[picture] : NULL;
}

/* How often the current screen should be re-rendered (ms): the
 * celebration screen moves every frame, the others follow the time. */
uint32_t df64_frame_period_ms(void);
/* True after repeated FT900 timeouts made the driver fall back to the
 * slow (Clicker 4) SPI pacing. */
bool df64_safe_pacing(void);

/* Global dimming for all 4 physical panels through the one FT900, independently of rendering mode.
 * Percent is clamped to 0..100 and scales both configured day/night FT900
 * brightness levels. 100 = normal, 0 = hardware brightness command 0.
 * For any nonzero percent, a nonzero base brightness stays at least 1.
 * Applies on the next df64_service() call even without new pixel writes.
 * Does not modify RGB565 framebuffer colors or disable automatic night dim.
 */
void df64_set_brightness_percent(uint8_t percent);
uint8_t df64_get_brightness_percent(void);
uint8_t df64_get_brightness_level(void); /* current raw FT900 command */

/* Initialize one FT900 and configure it for a daisy-chained 64x64 display. */
bool df64_init(void);
/* Render only if the previous canvas has completed transmission.  Returns
 * false when the previous frame is still being transferred. */
bool df64_render(const df64_time_t *clock,
                 const weather_data_t *weather,
                 const air_data_t *air,
                 bool wifi_connected);
/* A bounded number of dirty pixel commands; no assumption of fast HUB75 DMA. */
void df64_service(uint16_t max_pixels);
bool df64_busy(void);

/* Diagnostics for the single FT900 (failed XY are LOGICAL 0..63). */
extern volatile uint32_t df64_pixels_sent;
extern volatile uint32_t df64_ready_timeouts;
extern volatile uint32_t df64_recovery_attempts;
extern volatile uint16_t df64_failed_x;
extern volatile uint16_t df64_failed_y;
extern volatile uint32_t df64_completed_canvases;

/* Host-side verification hooks; absent from application use. */
#ifdef DF64_TEST
uint16_t df64_test_desired(uint16_t x, uint16_t y);
uint16_t df64_test_shown(uint16_t x, uint16_t y);
void df64_test_pixel(int x, int y, uint16_t value);
void df64_test_map(uint16_t logical_x, uint16_t logical_y,
                   uint16_t *ft900_x, uint16_t *ft900_y);
#endif

#endif
