/*
 * Wall clock: UTC from the ESP's SNTP, carried forward with the MCU's
 * monotonic uptime, shown in Europe/Belgrade time (EU summer time rules).
 *
 * The NECTO build estimated elapsed time from delays and pixel counts and
 * drifted between syncs; k_uptime_get() does not.
 *
 * All functions take the current uptime in ms so they are host testable.
 */
#ifndef SOVA_CLOCK_H
#define SOVA_CLOCK_H

#include <stdbool.h>
#include <stdint.h>
#include "digiframe64.h"

/* Parse an AT+CIPSNTPTIME? reply ("+CIPSNTPTIME:Mon Dec 14 17:05:09 2026")
 * into Unix seconds. Rejects the 1970 placeholder of an unsynced ESP. */
bool clock_parse_sntp(const char *reply, int64_t *unix_seconds);

void clock_set_utc(int64_t unix_seconds, int64_t uptime_ms);
bool clock_valid(void);
int64_t clock_utc_now(int64_t uptime_ms);   /* -1 before the first sync */

/* Belgrade local time for the renderer (t->valid false before a sync). */
void clock_local(int64_t uptime_ms, df64_time_t *t);

/* Calendar helpers (exposed for tests). */
int64_t clock_days_from_civil(int y, int m, int d);
void clock_civil_from_days(int64_t days, int *y, int *m, int *d);
int clock_belgrade_offset(int64_t unix_seconds);   /* 3600 or 7200 */

#endif
