/*
 * SoVa DigiFrame -- 64x64 LED matrix clock on Renesas EK-RA8D2 (Zephyr).
 *
 *   Click Shield for Arduino UNO v101, socket 1: WiFi ESP Click (ESP-AT
 *                                               over UART7, D0/D1)
 *   Click Shield for Arduino UNO v101, socket 2: Matrix RGB Click (one FT900
 *                                     drives four daisy-chained 32x32 panels)
 *
 * This is the Cortex-M85 image. Its display thread renders a frame on a
 * fixed period and streams the changed pixels to the FT900; it never waits
 * on the network.
 *
 *   Single-core build (west build):            the network thread
 *       (network.c) runs here too, at a higher priority.
 *   Dual-core build (west build --sysbuild):   the network thread runs on
 *       the Cortex-M33 (net_core/), and frame_ipc_display.c receives its
 *       results and commands over IPC.
 */
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

#include "app_config.h"
#include "clock.h"
#include "digiframe64.h"
#include "frame_state.h"

#if defined(CONFIG_DIGIFRAME_DUAL_CORE)
#include "frame_ipc_display.h"
#endif

LOG_MODULE_REGISTER(digiframe, LOG_LEVEL_INF);

#define DISPLAY_PRIORITY  7     /* below network: it is CPU/SPI bound */
#define PIXEL_BUDGET      64U   /* pixels per service call */

static void display_thread(void *a, void *b, void *c)
{
    ARG_UNUSED(a); ARG_UNUSED(b); ARG_UNUSED(c);
    weather_data_t w;
    air_data_t air;
    bool wifi;
    df64_time_t t;
    int64_t next_frame = 0;

    df64_set_mode((df64_mode_t)CONFIG_DIGIFRAME_START_MODE);
    while (!df64_init()) {
        LOG_ERR("Matrix RGB Click did not answer (RDY timeout); retrying");
        k_msleep(2000);
    }
    LOG_INF("Matrix RGB Click ready: 64x64, four panels");

    for (;;) {
        int64_t now = k_uptime_get();

        if (!df64_busy() && now >= next_frame) {
            frame_state_get(&w, &air, &wifi);
            clock_local(now, &t);
            (void)df64_render(&t, &w, &air, wifi);
            next_frame = now + df64_frame_period_ms();
        }
        if (df64_busy()) {
            df64_service(PIXEL_BUDGET);
            /* Brightness changes also go out through df64_service(). */
        } else {
            df64_service(0U);
            int64_t wait = next_frame - k_uptime_get();
            k_msleep(wait > 20 ? 20 : (wait > 0 ? (int32_t)wait : 1));
        }
    }
}

K_THREAD_DEFINE(display_tid, 4096, display_thread, NULL, NULL, NULL,
                DISPLAY_PRIORITY, 0, 0);

int main(void)
{
#if defined(CONFIG_DIGIFRAME_DUAL_CORE)
    LOG_INF("SoVa DigiFrame on %s: display here, network on the Cortex-M33",
            CONFIG_BOARD);
    if (!frame_ipc_display_start()) {
        LOG_ERR("IPC to the Cortex-M33 did not start: no network");
    }
#else
    /* Both threads start on their own (K_THREAD_DEFINE). */
    LOG_INF("SoVa DigiFrame on %s (single core)", CONFIG_BOARD);
#endif
    return 0;
}
