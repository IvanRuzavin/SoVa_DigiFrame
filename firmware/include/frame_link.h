/*
 * How the network code hands its results to the display.
 *
 *   Single-core build: frame_link_local.c stores them for the display
 *                      thread on the same core.
 *   Dual-core build:   net_core/src/frame_link_ipc.c (Cortex-M33) sends them
 *                      to the Cortex-M85 over IPC.
 *
 * Screen commands (mode, message, brightness) keep using the df64_set_*()
 * calls from digiframe64.h; on the M33 those are sent over IPC as well.
 */
#ifndef SOVA_FRAME_LINK_H
#define SOVA_FRAME_LINK_H

#include <stdbool.h>
#include <stdint.h>
#include "weather_data.h"

void frame_link_wifi(bool joined);
void frame_link_utc(int64_t unix_seconds);
void frame_link_weather(const weather_data_t *w);
void frame_link_air(const air_data_t *a);

#endif
