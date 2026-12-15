#include "frame_state.h"

#include <zephyr/init.h>
#include <zephyr/kernel.h>

static K_MUTEX_DEFINE(state_lock);
static weather_data_t weather;
static air_data_t air;
static bool wifi;

/* Before any thread runs, so the display never sees zeroed readings. */
static int frame_state_init(void)
{
    weather_data_clear(&weather);
    air_data_clear(&air);
    return 0;
}
SYS_INIT(frame_state_init, APPLICATION, 0);

void frame_state_set_wifi(bool joined)
{
    wifi = joined;
}

void frame_state_set_weather(const weather_data_t *w)
{
    k_mutex_lock(&state_lock, K_FOREVER);
    weather = *w;
    k_mutex_unlock(&state_lock);
}

void frame_state_set_air(const air_data_t *a)
{
    k_mutex_lock(&state_lock, K_FOREVER);
    air = *a;
    k_mutex_unlock(&state_lock);
}

void frame_state_get(weather_data_t *w, air_data_t *a, bool *wifi_joined)
{
    k_mutex_lock(&state_lock, K_FOREVER);
    *w = weather;
    *a = air;
    *wifi_joined = wifi;
    k_mutex_unlock(&state_lock);
}
