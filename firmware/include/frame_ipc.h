/*
 * Messages between the two cores in the dual-core build.
 *
 *   Cortex-M33 (network) -> Cortex-M85 (display):
 *     Wi-Fi state, UTC time, weather, air quality, and the screen commands
 *     that Telegram and the SoVa app give (mode, message, picture,
 *     brightness).
 *   Cortex-M85 -> Cortex-M33:
 *     the screen state, so Telegram replies and the app status report show
 *     what the display is really doing (the brightness schedule and the
 *     safe SPI pacing are decided on the M85).
 *
 * Both images are built by the same compiler with the same ABI, so the
 * structs are sent as they are. FRAME_IPC_VERSION must change whenever a
 * struct here, or weather_data_t / air_data_t, changes.
 */
#ifndef SOVA_FRAME_IPC_H
#define SOVA_FRAME_IPC_H

#include <stdint.h>
#include "digiframe64.h"
#include "weather_data.h"

#define FRAME_IPC_VERSION 3U
#define FRAME_IPC_ENDPOINT "frame"

enum frame_msg_type {
    /* M33 -> M85 */
    FRAME_MSG_WIFI = 1,
    FRAME_MSG_UTC,
    FRAME_MSG_WEATHER,
    FRAME_MSG_AIR,
    FRAME_MSG_SET_MODE,
    FRAME_MSG_SET_MESSAGE,
    FRAME_MSG_SET_BRIGHTNESS,
    FRAME_MSG_SET_PICTURE,
    /* M85 -> M33 */
    FRAME_MSG_STATE,
};

struct frame_msg_header {
    uint8_t type;      /* enum frame_msg_type */
    uint8_t version;   /* FRAME_IPC_VERSION */
    uint16_t reserved;
    uint32_t seq;      /* commands: number to acknowledge; 0 otherwise */
};

struct frame_screen_state {
    uint32_t ack_seq;             /* last command applied */
    int32_t mode;                 /* df64_mode_t */
    uint8_t brightness_percent;
    uint8_t brightness_level;     /* raw FT900 level now in use */
    uint8_t safe_pacing;
    uint8_t picture;              /* df64_picture_t */
    char message[DF64_MESSAGE_BYTES + 1U];   /* UTF-8 */
};

struct frame_msg {
    struct frame_msg_header hdr;
    union {
        uint8_t wifi_joined;
        int64_t utc_seconds;
        weather_data_t weather;
        air_data_t air;
        int32_t mode;
        char message[DF64_MESSAGE_BYTES + 1U];   /* UTF-8 */
        uint8_t brightness_percent;
        uint8_t picture;
        struct frame_screen_state state;
    } body;
};

/* Bytes to send for a message whose body is `body_size` long. */
#define FRAME_MSG_SIZE(body_size) (sizeof(struct frame_msg_header) + (body_size))

/* icmsg cannot read a message bigger than its receive buffer: the link
 * then stalls on that message for good. */
#ifdef CONFIG_PBUF_RX_READ_BUF_SIZE
#include <zephyr/toolchain.h>
BUILD_ASSERT(sizeof(struct frame_msg) <= CONFIG_PBUF_RX_READ_BUF_SIZE,
             "struct frame_msg does not fit CONFIG_PBUF_RX_READ_BUF_SIZE");
#endif

#endif
