/* Host stand-in for firmware/include/df_platform.h (no RTOS, no waits). */
#ifndef SOVA_DF_PLATFORM_H
#define SOVA_DF_PLATFORM_H

#define df_sleep_ms(ms)  ((void)(ms))
#define df_lock()        ((void)0)
#define df_unlock()      ((void)0)

#define DF_FAST_SPI_HZ   1000000U
#define DF_FAST_GAP_US   1000U
#define DF_SAFE_SPI_HZ   100000U
#define DF_SAFE_GAP_US   10000U
#define DF_AUTO_SAFE     1

#endif
