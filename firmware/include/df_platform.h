/*
 * The few OS services the display code needs. On the target they map to
 * Zephyr; the host tests (tests/host/include/df_platform.h) provide stubs
 * so the same digiframe64.c is tested on a PC.
 */
#ifndef SOVA_DF_PLATFORM_H
#define SOVA_DF_PLATFORM_H

#include <zephyr/kernel.h>

#define df_sleep_ms(ms)  k_msleep((int32_t)(ms))

/* Guards the mode, message, score and brightness that the network thread
 * changes while the display thread renders. */
extern struct k_mutex df64_state_lock;
#define df_lock()        k_mutex_lock(&df64_state_lock, K_FOREVER)
#define df_unlock()      k_mutex_unlock(&df64_state_lock)

#define DF_FAST_SPI_HZ   CONFIG_DIGIFRAME_MATRIX_SPI_HZ
#define DF_FAST_GAP_US   CONFIG_DIGIFRAME_PIXEL_GAP_US
#define DF_SAFE_SPI_HZ   CONFIG_DIGIFRAME_SAFE_SPI_HZ
#define DF_SAFE_GAP_US   CONFIG_DIGIFRAME_SAFE_PIXEL_GAP_US
#define DF_AUTO_SAFE     IS_ENABLED(CONFIG_DIGIFRAME_AUTO_SAFE_PACING)

#endif
