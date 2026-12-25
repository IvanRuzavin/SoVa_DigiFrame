/*
 * Dual-core build, Cortex-M33 side of the IPC link (see frame_ipc.h).
 *
 * frame_link_*(): the network results, sent to the display core. The last
 * values are kept and sent again whenever the link (re)connects.
 *
 * df64_*(): the screen calls that telegram_control.c and remote_control.c
 * make. A setter sends a command and waits briefly until the M85 has
 * applied it, so the getters right after it (Telegram's reply, the app
 * status) report the new state, including the brightness level the M85
 * computed.
 */
#include "frame_ipc.h"
#include "utf8_text.h"
#include "frame_link.h"
#include "clock.h"
#include "digiframe64.h"

#include <stdio.h>
#include <string.h>
#include <zephyr/device.h>
#include <zephyr/init.h>
#include <zephyr/ipc/ipc_service.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

LOG_MODULE_REGISTER(frame_link, LOG_LEVEL_INF);

#define ACK_TIMEOUT_MS 200

static struct ipc_ept ept;
static atomic_t bound;
static K_MUTEX_DEFINE(send_lock);      /* one sender at a time, owns tx_msg */
static struct frame_msg tx_msg;
static uint32_t next_seq = 1U;

/* Last network results, for a resend after (re)connecting. */
static K_MUTEX_DEFINE(last_lock);
static bool last_wifi;
static weather_data_t last_weather;
static air_data_t last_air;

/* The screen state as the M85 last reported it. */
static struct k_spinlock mirror_lock;
static struct frame_screen_state mirror;
static K_SEM_DEFINE(state_sem, 0, 1);

/* Sends tx_msg; caller holds send_lock and has filled the body. */
static bool send_locked(uint8_t type, uint32_t seq, size_t body_size)
{
    int ret;

    if (!atomic_get(&bound)) {
        return false;
    }
    tx_msg.hdr.type = type;
    tx_msg.hdr.version = FRAME_IPC_VERSION;
    tx_msg.hdr.reserved = 0U;
    tx_msg.hdr.seq = seq;
    for (int attempt = 0; attempt < 3; ++attempt) {
        ret = ipc_service_send(&ept, &tx_msg, FRAME_MSG_SIZE(body_size));
        if (ret >= 0) {
            return true;
        }
        k_msleep(2);   /* buffer full: let the M85 drain it */
    }
    LOG_WRN("Message %u to M85 not sent (%d)", (unsigned int)type, ret);
    return false;
}

/* ------------------------------------------------------------ network */

static void send_wifi(bool joined)
{
    k_mutex_lock(&send_lock, K_FOREVER);
    tx_msg.body.wifi_joined = joined ? 1U : 0U;
    (void)send_locked(FRAME_MSG_WIFI, 0U, sizeof(tx_msg.body.wifi_joined));
    k_mutex_unlock(&send_lock);
}

static void send_utc(int64_t unix_seconds)
{
    k_mutex_lock(&send_lock, K_FOREVER);
    tx_msg.body.utc_seconds = unix_seconds;
    (void)send_locked(FRAME_MSG_UTC, 0U, sizeof(tx_msg.body.utc_seconds));
    k_mutex_unlock(&send_lock);
}

static void send_weather(const weather_data_t *w)
{
    k_mutex_lock(&send_lock, K_FOREVER);
    tx_msg.body.weather = *w;
    (void)send_locked(FRAME_MSG_WEATHER, 0U, sizeof(tx_msg.body.weather));
    k_mutex_unlock(&send_lock);
}

static void send_air(const air_data_t *a)
{
    k_mutex_lock(&send_lock, K_FOREVER);
    tx_msg.body.air = *a;
    (void)send_locked(FRAME_MSG_AIR, 0U, sizeof(tx_msg.body.air));
    k_mutex_unlock(&send_lock);
}

void frame_link_wifi(bool joined)
{
    k_mutex_lock(&last_lock, K_FOREVER);
    last_wifi = joined;
    k_mutex_unlock(&last_lock);
    send_wifi(joined);
}

void frame_link_utc(int64_t unix_seconds)
{
    /* Kept here too, so a reconnect can send the time as of then. */
    clock_set_utc(unix_seconds, k_uptime_get());
    send_utc(unix_seconds);
}

void frame_link_weather(const weather_data_t *w)
{
    k_mutex_lock(&last_lock, K_FOREVER);
    last_weather = *w;
    k_mutex_unlock(&last_lock);
    send_weather(w);
}

void frame_link_air(const air_data_t *a)
{
    k_mutex_lock(&last_lock, K_FOREVER);
    last_air = *a;
    k_mutex_unlock(&last_lock);
    send_air(a);
}

static void resend_all(struct k_work *work)
{
    bool wifi;
    weather_data_t w;
    air_data_t a;

    ARG_UNUSED(work);
    k_mutex_lock(&last_lock, K_FOREVER);
    wifi = last_wifi;
    w = last_weather;
    a = last_air;
    k_mutex_unlock(&last_lock);

    send_wifi(wifi);
    send_weather(&w);
    send_air(&a);
    if (clock_valid()) {
        send_utc(clock_utc_now(k_uptime_get()));
    }
}
static K_WORK_DEFINE(resend_work, resend_all);

/* ------------------------------------------------------------- screen */

static void wait_for_ack(uint32_t seq)
{
    int64_t deadline = k_uptime_get() + ACK_TIMEOUT_MS;

    for (;;) {
        k_spinlock_key_t key = k_spin_lock(&mirror_lock);
        int32_t behind = (int32_t)(seq - mirror.ack_seq);

        k_spin_unlock(&mirror_lock, key);
        if (behind <= 0) {
            return;
        }
        int64_t left = deadline - k_uptime_get();
        if (left <= 0) {
            LOG_WRN("M85 did not confirm command %u", (unsigned int)seq);
            return;
        }
        (void)k_sem_take(&state_sem, K_MSEC(left));
    }
}

/* Sends tx_msg as a command and waits for the M85 to apply it. */
static void send_command(uint8_t type, size_t body_size)
{
    uint32_t seq = next_seq++;
    bool sent = send_locked(type, seq, body_size);

    k_mutex_unlock(&send_lock);
    if (sent) {
        wait_for_ack(seq);
    } else {
        LOG_WRN("Display core not connected: command %u dropped", (unsigned int)type);
    }
}

void df64_set_mode(df64_mode_t mode)
{
    if ((unsigned int)mode > (unsigned int)DF64_GEOMETRY) {
        return;
    }
    k_spinlock_key_t key = k_spin_lock(&mirror_lock);
    mirror.mode = (int32_t)mode;
    k_spin_unlock(&mirror_lock, key);

    k_mutex_lock(&send_lock, K_FOREVER);
    tx_msg.body.mode = (int32_t)mode;
    send_command(FRAME_MSG_SET_MODE, sizeof(tx_msg.body.mode));
}

df64_mode_t df64_get_mode(void)
{
    k_spinlock_key_t key = k_spin_lock(&mirror_lock);
    df64_mode_t mode = (df64_mode_t)mirror.mode;

    k_spin_unlock(&mirror_lock, key);
    return mode;
}

void df64_set_message(const char *message)
{
    if (!message) {
        return;
    }
    k_mutex_lock(&send_lock, K_FOREVER);
    message_clean(tx_msg.body.message, sizeof(tx_msg.body.message),
                  DF64_MESSAGE_MAX, message);
    send_command(FRAME_MSG_SET_MESSAGE, sizeof(tx_msg.body.message));
}

void df64_get_message(char *out, size_t capacity)
{
    if (!out || !capacity) {
        return;
    }
    k_spinlock_key_t key = k_spin_lock(&mirror_lock);
    (void)snprintf(out, capacity, "%s", mirror.message);
    k_spin_unlock(&mirror_lock, key);
}

void df64_set_picture(df64_picture_t picture)
{
    if ((unsigned int)picture >= (unsigned int)DF64_PICTURE_COUNT) {
        return;
    }
    k_spinlock_key_t key = k_spin_lock(&mirror_lock);
    mirror.picture = (uint8_t)picture;
    k_spin_unlock(&mirror_lock, key);

    k_mutex_lock(&send_lock, K_FOREVER);
    tx_msg.body.picture = (uint8_t)picture;
    send_command(FRAME_MSG_SET_PICTURE, sizeof(tx_msg.body.picture));
}

df64_picture_t df64_get_picture(void)
{
    k_spinlock_key_t key = k_spin_lock(&mirror_lock);
    df64_picture_t picture = (df64_picture_t)mirror.picture;

    k_spin_unlock(&mirror_lock, key);
    return picture;
}

void df64_set_brightness_percent(uint8_t percent)
{
    k_mutex_lock(&send_lock, K_FOREVER);
    tx_msg.body.brightness_percent = percent > 100U ? 100U : percent;
    send_command(FRAME_MSG_SET_BRIGHTNESS, sizeof(tx_msg.body.brightness_percent));
}

uint8_t df64_get_brightness_percent(void)
{
    k_spinlock_key_t key = k_spin_lock(&mirror_lock);
    uint8_t percent = mirror.brightness_percent;

    k_spin_unlock(&mirror_lock, key);
    return percent;
}

uint8_t df64_get_brightness_level(void)
{
    k_spinlock_key_t key = k_spin_lock(&mirror_lock);
    uint8_t level = mirror.brightness_level;

    k_spin_unlock(&mirror_lock, key);
    return level;
}

bool df64_safe_pacing(void)
{
    k_spinlock_key_t key = k_spin_lock(&mirror_lock);
    bool safe = mirror.safe_pacing != 0U;

    k_spin_unlock(&mirror_lock, key);
    return safe;
}

/* ---------------------------------------------------------------- IPC */

static void ep_bound(void *priv)
{
    ARG_UNUSED(priv);
    atomic_set(&bound, 1);
    LOG_INF("Connected to the display core (Cortex-M85)");
    (void)k_work_submit(&resend_work);
}

static void ep_received(const void *data, size_t len, void *priv)
{
    const struct frame_msg *msg = data;

    ARG_UNUSED(priv);
    if (len < FRAME_MSG_SIZE(sizeof(msg->body.state)) ||
        msg->hdr.version != FRAME_IPC_VERSION ||
        msg->hdr.type != FRAME_MSG_STATE) {
        LOG_ERR("Bad message from M85 (%u bytes): rebuild both images",
                (unsigned int)len);
        return;
    }
    k_spinlock_key_t key = k_spin_lock(&mirror_lock);
    mirror = msg->body.state;
    mirror.message[DF64_MESSAGE_BYTES] = '\0';
    k_spin_unlock(&mirror_lock, key);
    k_sem_give(&state_sem);
}

static const struct ipc_ept_cfg ep_cfg = {
    .name = FRAME_IPC_ENDPOINT,
    .cb = {
        .bound = ep_bound,
        .received = ep_received,
    },
};

static int frame_link_init(void)
{
    const struct device *ipc = DEVICE_DT_GET(DT_NODELABEL(ipc0));
    int ret;

    weather_data_clear(&last_weather);
    air_data_clear(&last_air);
    mirror.mode = CONFIG_DIGIFRAME_START_MODE;

    ret = ipc_service_open_instance(ipc);
    if (ret < 0 && ret != -EALREADY) {
        LOG_ERR("ipc_service_open_instance: %d", ret);
        return 0;
    }
    ret = ipc_service_register_endpoint(ipc, &ept, &ep_cfg);
    if (ret < 0) {
        LOG_ERR("ipc_service_register_endpoint: %d", ret);
    }
    return 0;
}
/* Before the network thread starts, which happens after APPLICATION init. */
SYS_INIT(frame_link_init, APPLICATION, CONFIG_APPLICATION_INIT_PRIORITY);
