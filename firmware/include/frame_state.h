/*
 * What the display shows besides the time: the latest weather, air quality
 * and Wi-Fi state. Lives on the core that drives the display (the M85).
 * Written by the network code (single-core) or the IPC receiver
 * (dual-core), read by the display thread.
 */
#ifndef SOVA_FRAME_STATE_H
#define SOVA_FRAME_STATE_H

#include <stdbool.h>
#include "weather_data.h"

void frame_state_set_wifi(bool joined);
void frame_state_set_weather(const weather_data_t *w);
void frame_state_set_air(const air_data_t *a);
void frame_state_get(weather_data_t *w, air_data_t *a, bool *wifi_joined);

#endif
