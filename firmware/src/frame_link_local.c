/* Single-core build: the network thread and the display share one core. */
#include "frame_link.h"
#include "frame_state.h"
#include "clock.h"

#include <zephyr/kernel.h>

void frame_link_wifi(bool joined)
{
    frame_state_set_wifi(joined);
}

void frame_link_utc(int64_t unix_seconds)
{
    clock_set_utc(unix_seconds, k_uptime_get());
}

void frame_link_weather(const weather_data_t *w)
{
    frame_state_set_weather(w);
}

void frame_link_air(const air_data_t *a)
{
    frame_state_set_air(a);
}
