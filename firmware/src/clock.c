#include "clock.h"

#include <stdio.h>
#include <string.h>

static bool synced;
static int64_t base_unix;
static int64_t base_uptime_ms;

/* Howard Hinnant's civil-date algorithms (proleptic Gregorian). */
int64_t clock_days_from_civil(int y, int m, int d)
{
    int64_t era, yoe, doy, doe;
    y -= m <= 2;
    era = (y >= 0 ? y : y - 399) / 400;
    yoe = y - era * 400;
    doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

void clock_civil_from_days(int64_t z, int *y, int *m, int *d)
{
    int64_t era, doe, yoe, doy, mp;
    z += 719468;
    era = (z >= 0 ? z : z - 146096) / 146097;
    doe = z - era * 146097;
    yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    mp = (5 * doy + 2) / 153;
    *d = (int)(doy - (153 * mp + 2) / 5 + 1);
    *m = (int)(mp < 10 ? mp + 3 : mp - 9);
    *y = (int)(yoe + era * 400 + (*m <= 2));
}

static int64_t floor_div(int64_t a, int64_t b)
{
    int64_t q = a / b;
    return (a % b != 0 && ((a < 0) != (b < 0))) ? q - 1 : q;
}

/* Unix seconds of 01:00 UTC on the last Sunday of the month. */
static int64_t last_sunday_0100_utc(int year, int month)
{
    int64_t days = clock_days_from_civil(year, month, 31);
    int weekday = (int)((days % 7 + 11) % 7);   /* 1970-01-01 was Thursday */
    return (days - weekday) * 86400 + 3600;
}

int clock_belgrade_offset(int64_t unix_seconds)
{
    int y, m, d;
    clock_civil_from_days(floor_div(unix_seconds, 86400), &y, &m, &d);
    (void)m; (void)d;
    return (unix_seconds >= last_sunday_0100_utc(y, 3) &&
            unix_seconds < last_sunday_0100_utc(y, 10)) ? 7200 : 3600;
}

bool clock_parse_sntp(const char *reply, int64_t *unix_seconds)
{
    static const char *const months[12] = {
        "Jan", "Feb", "Mar", "Apr", "May", "Jun",
        "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"
    };
    char dow[4] = {0}, mon[4] = {0};
    int day, h, mi, s, year, month = 0;
    const char *p;

    if (!reply || !unix_seconds) {
        return false;
    }
    p = strstr(reply, "+CIPSNTPTIME:");
    if (!p) {
        return false;
    }
    p += strlen("+CIPSNTPTIME:");
    if (sscanf(p, " %3s %3s %d %d:%d:%d %d", dow, mon, &day, &h, &mi, &s, &year) != 7) {
        return false;
    }
    for (int i = 0; i < 12; ++i) {
        if (strncmp(mon, months[i], 3) == 0) {
            month = i + 1;
        }
    }
    if (year < 2024 || month == 0 || day < 1 || day > 31 ||
        h < 0 || h > 23 || mi < 0 || mi > 59 || s < 0 || s > 60) {
        return false;
    }
    *unix_seconds = clock_days_from_civil(year, month, day) * 86400 +
                    h * 3600 + mi * 60 + (s == 60 ? 59 : s);
    return true;
}

void clock_set_utc(int64_t unix_seconds, int64_t uptime_ms)
{
    base_unix = unix_seconds;
    base_uptime_ms = uptime_ms;
    synced = true;
}

bool clock_valid(void)
{
    return synced;
}

int64_t clock_utc_now(int64_t uptime_ms)
{
    if (!synced) {
        return -1;
    }
    return base_unix + floor_div(uptime_ms - base_uptime_ms, 1000);
}

void clock_local(int64_t uptime_ms, df64_time_t *t)
{
    int64_t utc = clock_utc_now(uptime_ms), local, days, secs;

    memset(t, 0, sizeof(*t));
    t->anim_ms = (uint32_t)uptime_ms;
    if (utc < 0) {
        return;
    }
    local = utc + clock_belgrade_offset(utc);
    days = floor_div(local, 86400);
    secs = local - days * 86400;
    clock_civil_from_days(days, &t->year, &t->month, &t->day);
    t->weekday = (int)((days % 7 + 11) % 7);   /* 0 = Sunday */
    t->hour = (int)(secs / 3600);
    t->minute = (int)((secs / 60) % 60);
    t->second = (int)(secs % 60);
    t->valid = true;
}
