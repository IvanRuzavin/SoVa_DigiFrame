/*
 * SoVa DigiFrame, Cortex-M33 image (dual-core build only).
 *
 * Runs the network thread (../../src/network.c): the WiFi ESP Click on
 * UART7, SNTP, Open-Meteo, Telegram and the SoVa app. Results and screen
 * commands go to the Cortex-M85, which drives the display (frame_link_ipc.c).
 * Its log is printed by the M85 on the J-Link serial port, marked "m33".
 */
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

LOG_MODULE_REGISTER(net_core, LOG_LEVEL_INF);

int main(void)
{
    /* The network thread starts on its own (K_THREAD_DEFINE). */
    LOG_INF("SoVa DigiFrame network core on %s", CONFIG_BOARD);
    return 0;
}
