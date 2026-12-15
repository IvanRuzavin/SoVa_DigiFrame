/*
 * Network thread: joins Wi-Fi, syncs time (SNTP on the ESP), fetches
 * weather and air quality, and takes commands from the SoVa app (Firestore)
 * and the Telegram bot. All HTTPS goes through the ESP's TLS, one request
 * at a time.
 *
 * Runs on the Cortex-M85 next to the display in the single-core build, and
 * alone on the Cortex-M33 in the dual-core build. Results go to the display
 * through frame_link.h; screen commands through df64_set_*().
 */
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <stdio.h>
#include <string.h>

#include "clock.h"
#include "esp_at_net.h"
#include "esp_uart.h"
#include "frame_link.h"
#include "remote_control.h"
#include "secrets.h"
#include "telegram_control.h"
#include "weather_data.h"

LOG_MODULE_REGISTER(network, LOG_LEVEL_INF);

#define NETWORK_PRIORITY  5     /* mostly sleeps waiting for the ESP */

#define SNTP_RESYNC_MS        (10LL * 60 * 1000)
#define SNTP_RETRY_MS         (5LL * 1000)
#define WIFI_RETRY_MS         (5LL * 1000)
#define WIFI_CHECK_MS         (60LL * 1000)
#define WEATHER_REFRESH_MS    (20LL * 60 * 1000)
#define AIR_REFRESH_MS        (30LL * 60 * 1000)

#define METEO_HOST "api.open-meteo.com"
#define AIR_HOST   "air-quality-api.open-meteo.com"
#define WEATHER_PATH \
  "/v1/forecast?latitude=44.7866&longitude=20.4489" \
  "&current=temperature_2m,relative_humidity_2m,apparent_temperature,is_day," \
  "precipitation,weather_code,cloud_cover,pressure_msl,wind_speed_10m," \
  "wind_direction_10m,wind_gusts_10m" \
  "&daily=temperature_2m_max,temperature_2m_min,precipitation_probability_max," \
  "sunrise,sunset,daylight_duration,uv_index_max" \
  "&timezone=Europe%2FBelgrade&forecast_days=1"
#define AIR_PATH \
  "/v1/air-quality?latitude=44.7866&longitude=20.4489" \
  "&current=us_aqi,pm2_5,pm10&timezone=Europe%2FBelgrade&forecast_days=1"

static bool wifi_joined;

static bool wifi_join(void)
{
    char command[160];
    unsigned int i;

    for (i = 0; i < 6U; ++i) {
        if (esp_at_command("AT", 1500U)) {
            break;
        }
        k_msleep(500);
    }
    if (i == 6U) {
        LOG_ERR("ESP-AT did not answer: check SW4-4 and the WiFi ESP Click");
        esp_uart_power_cycle();
        return false;
    }
    (void)esp_at_command("ATE0", 1500U);
    if (esp_at_command("AT+GMR", 2000U)) {
        LOG_INF("ESP firmware: %s", esp_at_last_response());
    }
    if (!esp_at_command("AT+CWMODE=1", 2500U)) {
        return false;
    }
    if (snprintf(command, sizeof(command), "AT+CWJAP=\"%s\",\"%s\"",
                 WIFI_SSID, WIFI_PASSWORD) >= (int)sizeof(command)) {
        LOG_ERR("Wi-Fi SSID/password too long");
        return false;
    }
    LOG_INF("Joining Wi-Fi %s ...", WIFI_SSID);
    if (!esp_at_command(command, 35000U)) {
        LOG_ERR("Wi-Fi join failed: 2.4 GHz signal and credentials?");
        return false;
    }
    memset(command, 0, sizeof(command));
    if (esp_at_command("AT+CIFSR", 3000U)) {
        LOG_INF("Wi-Fi connected");
    }
    /* UTC from the ESP; the Belgrade offset is applied in clock.c. */
    if (!esp_at_command("AT+CIPSNTPCFG=1,0,\"pool.ntp.org\",\"time.google.com\"", 3500U)) {
        LOG_WRN("SNTP setup failed: %s", esp_at_last_response());
    }
    return true;
}

static bool wifi_still_joined(void)
{
    return esp_at_command("AT+CWJAP?", 2500U) &&
           strstr(esp_at_last_response(), "+CWJAP:") != NULL;
}

static bool sync_time(void)
{
    int64_t utc;
    if (!esp_at_command("AT+CIPSNTPTIME?", 2500U) ||
        !clock_parse_sntp(esp_at_last_response(), &utc)) {
        return false;
    }
    frame_link_utc(utc);
    return true;
}

#if defined(CONFIG_DIGIFRAME_WEATHER)
static char json_body[3000];

static void fetch_weather(void)
{
    weather_data_t next;
    int code = 0;
    bool ok = esp_at_get_https(METEO_HOST, WEATHER_PATH, json_body, sizeof(json_body), &code) &&
              weather_parse(json_body, &next);
    if (!ok) {
        /* Show "--" rather than a stale reading. */
        weather_data_clear(&next);
        LOG_WRN("Weather failed (HTTP %d, %s: %s)", code, esp_at_last_stage(),
                esp_at_last_error());
    }
    frame_link_weather(&next);
}

static void fetch_air(void)
{
    air_data_t next;
    int code = 0;
    bool ok = esp_at_get_https(AIR_HOST, AIR_PATH, json_body, sizeof(json_body), &code) &&
              air_parse(json_body, &next);
    if (!ok) {
        air_data_clear(&next);
        LOG_WRN("Air quality failed (HTTP %d, %s)", code, esp_at_last_error());
    }
    frame_link_air(&next);
}
#endif

static void network_thread(void *a, void *b, void *c)
{
    ARG_UNUSED(a); ARG_UNUSED(b); ARG_UNUSED(c);
    int64_t next_sntp = 0, next_wifi_check = 0;
    int64_t next_weather = 0, next_air = 0;
    int64_t next_app = 0, next_status = 0, next_telegram = 0;

    if (!esp_uart_init()) {
        return;
    }
    esp_uart_power_cycle();

    for (;;) {
        int64_t now = k_uptime_get();

        if (!wifi_joined) {
            if (!wifi_join()) {
                k_msleep(WIFI_RETRY_MS);
                continue;
            }
            wifi_joined = true;
            frame_link_wifi(true);
            next_sntp = next_app = next_status = next_telegram = now;
            next_wifi_check = now + WIFI_CHECK_MS;
        }

        if (now >= next_sntp) {
            next_sntp = now + (sync_time() ? SNTP_RESYNC_MS : SNTP_RETRY_MS);
        }

#if defined(CONFIG_DIGIFRAME_APP_CONTROL)
        /* App commands first: they are what a person is waiting for. */
        if (now >= next_app) {
            (void)remote_poll(now);
            next_app = k_uptime_get() + CONFIG_DIGIFRAME_APP_POLL_MS;
            if (remote_take_applied()) {
                next_status = 0;   /* tell the app right away */
            }
        }
        if (k_uptime_get() >= next_status) {
            (void)remote_report_status(k_uptime_get());
            next_status = k_uptime_get() + CONFIG_DIGIFRAME_STATUS_PERIOD_S * 1000LL;
        }
#endif

#if defined(CONFIG_DIGIFRAME_TELEGRAM)
        if (k_uptime_get() >= next_telegram) {
            (void)telegram_poll_once(TELEGRAM_BOT_TOKEN, TELEGRAM_ALLOWED_CHAT_ID);
            next_telegram = k_uptime_get() + CONFIG_DIGIFRAME_TELEGRAM_POLL_MS;
        }
#endif

#if defined(CONFIG_DIGIFRAME_WEATHER)
        if (k_uptime_get() >= next_weather) {
            fetch_weather();
            next_weather = k_uptime_get() + WEATHER_REFRESH_MS;
        }
        if (k_uptime_get() >= next_air) {
            fetch_air();
            next_air = k_uptime_get() + AIR_REFRESH_MS;
        }
#endif

        if (k_uptime_get() >= next_wifi_check) {
            if (!wifi_still_joined()) {
                LOG_WRN("Wi-Fi lost; the clock keeps running from uptime");
                wifi_joined = false;
                frame_link_wifi(false);
            }
            next_wifi_check = k_uptime_get() + WIFI_CHECK_MS;
        }
        k_msleep(50);
    }
}

K_THREAD_DEFINE(network_tid, 8192, network_thread, NULL, NULL, NULL,
                NETWORK_PRIORITY, 0, 0);
