/*
 * Dual-core build, Cortex-M85 side: receives the network results and the
 * screen commands from the Cortex-M33, and sends back the screen state
 * (after every command, and once a second for the brightness schedule).
 */
#include "frame_ipc_display.h"
#include "frame_ipc.h"
#include "frame_state.h"
#include "clock.h"
#include "digiframe64.h"

#include <string.h>
#include <zephyr/device.h>
#include <zephyr/ipc/ipc_service.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

LOG_MODULE_REGISTER(frame_ipc, LOG_LEVEL_INF);

#define STATE_PERIOD_MS 1000

static struct ipc_ept ept;
static atomic_t bound;
static atomic_t ack_seq;

static void send_state(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(state_work, send_state);

static void send_state(struct k_work *work)
{
    struct frame_msg msg = {0};
    int ret;

    ARG_UNUSED(work);
    if (atomic_get(&bound)) {
        msg.hdr.type = FRAME_MSG_STATE;
        msg.hdr.version = FRAME_IPC_VERSION;
        msg.body.state.ack_seq = (uint32_t)atomic_get(&ack_seq);
        msg.body.state.mode = (int32_t)df64_get_mode();
        msg.body.state.brightness_percent = df64_get_brightness_percent();
        msg.body.state.brightness_level = df64_get_brightness_level();
        msg.body.state.safe_pacing = df64_safe_pacing() ? 1U : 0U;
        msg.body.state.picture = (uint8_t)df64_get_picture();
        df64_get_message(msg.body.state.message, sizeof(msg.body.state.message));
        ret = ipc_service_send(&ept, &msg,
                               FRAME_MSG_SIZE(sizeof(msg.body.state)));
        if (ret < 0) {
            LOG_WRN("State to M33 not sent (%d)", ret);
        }
    }
    (void)k_work_reschedule(&state_work, K_MSEC(STATE_PERIOD_MS));
}

static void ep_bound(void *priv)
{
    ARG_UNUSED(priv);
    atomic_set(&bound, 1);
    LOG_INF("Cortex-M33 connected");
    (void)k_work_reschedule(&state_work, K_NO_WAIT);
}

static bool body_fits(size_t len, size_t body_size)
{
    return len >= FRAME_MSG_SIZE(body_size);
}

static void ep_received(const void *data, size_t len, void *priv)
{
    const struct frame_msg *msg = data;
    bool command = false;

    ARG_UNUSED(priv);
    if (len < sizeof(msg->hdr) || msg->hdr.version != FRAME_IPC_VERSION) {
        LOG_ERR("Bad message from M33 (%u bytes, version %u): rebuild both images",
                (unsigned int)len, len ? (unsigned int)msg->hdr.version : 0U);
        return;
    }

    switch (msg->hdr.type) {
    case FRAME_MSG_WIFI:
        if (body_fits(len, sizeof(msg->body.wifi_joined))) {
            frame_state_set_wifi(msg->body.wifi_joined != 0U);
        }
        break;
    case FRAME_MSG_UTC:
        if (body_fits(len, sizeof(msg->body.utc_seconds))) {
            clock_set_utc(msg->body.utc_seconds, k_uptime_get());
        }
        break;
    case FRAME_MSG_WEATHER:
        if (body_fits(len, sizeof(msg->body.weather))) {
            frame_state_set_weather(&msg->body.weather);
        }
        break;
    case FRAME_MSG_AIR:
        if (body_fits(len, sizeof(msg->body.air))) {
            frame_state_set_air(&msg->body.air);
        }
        break;
    case FRAME_MSG_SET_MODE:
        if (body_fits(len, sizeof(msg->body.mode))) {
            df64_set_mode((df64_mode_t)msg->body.mode);
            command = true;
        }
        break;
    case FRAME_MSG_SET_MESSAGE:
        if (body_fits(len, sizeof(msg->body.message))) {
            char text[DF64_MESSAGE_BYTES + 1U];

            memcpy(text, msg->body.message, sizeof(text));
            text[DF64_MESSAGE_BYTES] = '\0';
            df64_set_message(text);
            command = true;
        }
        break;
    case FRAME_MSG_SET_BRIGHTNESS:
        if (body_fits(len, sizeof(msg->body.brightness_percent))) {
            df64_set_brightness_percent(msg->body.brightness_percent);
            command = true;
        }
        break;
    case FRAME_MSG_SET_PICTURE:
        if (body_fits(len, sizeof(msg->body.picture))) {
            df64_set_picture((df64_picture_t)msg->body.picture);
            command = true;
        }
        break;
    default:
        LOG_WRN("Unknown message %u from M33", (unsigned int)msg->hdr.type);
        break;
    }

    if (command) {
        /* The M33 waits for this to answer Telegram / the app. */
        atomic_set(&ack_seq, (atomic_val_t)msg->hdr.seq);
        (void)k_work_reschedule(&state_work, K_NO_WAIT);
    }
}

static const struct ipc_ept_cfg ep_cfg = {
    .name = FRAME_IPC_ENDPOINT,
    .cb = {
        .bound = ep_bound,
        .received = ep_received,
    },
};

bool frame_ipc_display_start(void)
{
    const struct device *ipc = DEVICE_DT_GET(DT_NODELABEL(ipc0));
    int ret;

    ret = ipc_service_open_instance(ipc);
    if (ret < 0 && ret != -EALREADY) {
        LOG_ERR("ipc_service_open_instance: %d", ret);
        return false;
    }
    ret = ipc_service_register_endpoint(ipc, &ept, &ep_cfg);
    if (ret < 0) {
        LOG_ERR("ipc_service_register_endpoint: %d", ret);
        return false;
    }
    return true;
}
