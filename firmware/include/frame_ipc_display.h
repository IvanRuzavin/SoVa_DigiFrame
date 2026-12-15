/* Dual-core build, Cortex-M85 side of the IPC link (see frame_ipc.h). */
#ifndef SOVA_FRAME_IPC_DISPLAY_H
#define SOVA_FRAME_IPC_DISPLAY_H

#include <stdbool.h>

/* Open the IPC endpoint. The M33 is started by the SoC code during boot
 * (CONFIG_SOC_RA_ENABLE_START_SECOND_CORE), so it may already be waiting. */
bool frame_ipc_display_start(void);

#endif
