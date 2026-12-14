#include "weather_data.h"
#include <ctype.h>
#include <stdio.h>
#include <string.h>

/* Small, allocation-free JSON field reader. This intentionally looks up fields
 * ONLY within the requested top-level object and supports its scalar values and
 * one-element daily arrays. No ArduinoJson dependency or large heap use. */
static const char *skip_ws(const char *p)
{
    while (p && (*p == ' ' || *p == '\r' || *p == '\n' || *p == '\t')) ++p;
    return p;
}

static const char *skip_json_string(const char *p)
{
    /* p starts at opening double quote. */
    ++p;
    while (*p) {
        if (*p == '\\' && p[1]) { p += 2; continue; }
        if (*p++ == '"') break;
    }
    return p;
}

static const char *skip_json_value(const char *p)
{
    int depth = 0;
    char opener = *p;
    p = skip_ws(p);
    opener = *p;
    if (opener == '"') return skip_json_string(p);
    if (opener == '{' || opener == '[') {
        char closer = (opener == '{') ? '}' : ']';
        ++p;
        while (*p) {
            if (*p == '"') { p = skip_json_string(p); continue; }
            if (*p == opener) ++depth;
            else if (*p == closer) {
                if (depth == 0) return p + 1;
                --depth;
            }
            ++p;
        }
        return p;
    }
    while (*p && *p != ',' && *p != '}' && *p != ']') ++p;
    return p;
}

/* Find member of *one* JSON object, scanning string keys, not substring values. */
static const char *member(const char *obj, const char *key)
{
    const char *p = skip_ws(obj);
    size_t len = strlen(key);
    if (!p || *p != '{') return NULL;
    ++p;
    while (*(p = skip_ws(p)) && *p != '}') {
        const char *key_begin;
        size_t actual_len;
        if (*p != '"') return NULL;
        key_begin = p + 1;
        p = skip_json_string(p);
        actual_len = (size_t)((p - 1) - key_begin);
        p = skip_ws(p);
        if (*p != ':') return NULL;
        p = skip_ws(p + 1);
        if (actual_len == len && strncmp(key_begin, key, len) == 0) return p;
        p = skip_ws(skip_json_value(p));
        if (*p == ',') ++p;
        else if (*p != '}') return NULL;
    }
    return NULL;
}

static int number_x10(const char *v)
{
    int sign = 1, integer = 0, decimal = 0;
    bool any = false;
    if (!v) return DATA_MISSING;
    v = skip_ws(v);
    if (*v == '-') { sign = -1; ++v; }
    if (*v == '+') ++v;
    while (isdigit((unsigned char)*v)) {
        any = true;
        if (integer > 10000000) return DATA_MISSING;
        integer = integer * 10 + (*v++ - '0');
    }
    if (*v == '.') {
        ++v;
        if (isdigit((unsigned char)*v)) {
            decimal = *v++ - '0';
            /* Round to one decimal place. */
            if (isdigit((unsigned char)*v) && *v >= '5') ++decimal;
        }
    }
    if (!any) return DATA_MISSING;
    return sign * (integer * 10 + decimal);
}

static int field_x10(const char *obj, const char *key)
{
    return number_x10(member(obj, key));
}

static int field_int(const char *obj, const char *key)
{
    int val = field_x10(obj, key);
    if (val == DATA_MISSING) return DATA_MISSING;
    return val / 10;
}

static bool field_string(const char *obj, const char *key, char *out, size_t cap)
{
    const char *p = member(obj, key), *start;
    size_t n;
    if (!p || *p != '"' || cap == 0) return false;
    start = ++p;
    while (*p && *p != '"') { if (*p == '\\') return false; ++p; }
    if (*p != '"') return false;
    n = (size_t)(p - start);
    if (n >= cap) return false;
    memcpy(out, start, n); out[n] = '\0';
    return true;
}

static bool daily_number(const char *obj, const char *key, int *out, bool integer)
{
    const char *p = member(obj, key);
    int v;
    if (!p) return false;
    p = skip_ws(p);
    if (*p++ != '[') return false;
    v = number_x10(skip_ws(p));
    if (v == DATA_MISSING) return false;
    *out = integer ? v / 10 : v;
    return true;
}

static bool daily_string(const char *obj, const char *key, char *out, size_t cap)
{
    const char *p = member(obj, key), *start;
    size_t n;
    if (!p || cap == 0) return false;
    p = skip_ws(p);
    if (*p++ != '[') return false;
    p = skip_ws(p);
    if (*p++ != '"') return false;
    start = p;
    while (*p && *p != '"') ++p;
    if (!*p) return false;
    n = (size_t)(p - start);
    if (n >= cap) return false;
    memcpy(out, start, n); out[n] = '\0';
    return true;
}

static void hhmm_from_iso(char dst[8], const char *src)
{
    /* From 2026-10-15T18:12 or 2026-10-15T18:12:00 -> 18:12 */
    if (strlen(src) >= 16 && src[10] == 'T') {
        memcpy(dst, src + 11, 5); dst[5] = '\0';
    }
}

void weather_data_clear(weather_data_t *w)
{
    memset(w, 0, sizeof(*w));
    w->temperature_x10 = w->feels_like_x10 = w->relative_humidity = DATA_MISSING;
    w->weather_code = w->is_day = w->precipitation_x10 = DATA_MISSING;
    w->cloud_cover = w->pressure_x10 = w->wind_speed_x10 = DATA_MISSING;
    w->wind_direction = w->wind_gusts_x10 = w->today_low_x10 = DATA_MISSING;
    w->today_high_x10 = w->rain_chance = w->uv_index_x10 = DATA_MISSING;
    w->daylight_minutes = DATA_MISSING;
    w->utc_offset_seconds = DATA_MISSING;
}

void air_data_clear(air_data_t *a)
{
    memset(a, 0, sizeof(*a));
    a->us_aqi = a->pm2_5_x10 = a->pm10_x10 = DATA_MISSING;
}

bool weather_parse(const char *json, weather_data_t *w)
{
    const char *current, *daily;
    int daylight_secs;
    char sunrise_iso[32] = "", sunset_iso[32] = "";
    weather_data_clear(w);
    current = member(json, "current");
    daily = member(json, "daily");
    if (!current || !daily) return false;
    w->temperature_x10 = field_x10(current, "temperature_2m");
    w->feels_like_x10 = field_x10(current, "apparent_temperature");
    w->relative_humidity = field_int(current, "relative_humidity_2m");
    w->weather_code = field_int(current, "weather_code");
    w->is_day = field_int(current, "is_day");
    w->precipitation_x10 = field_x10(current, "precipitation");
    w->cloud_cover = field_int(current, "cloud_cover");
    w->pressure_x10 = field_x10(current, "pressure_msl");
    w->wind_speed_x10 = field_x10(current, "wind_speed_10m");
    w->wind_direction = field_int(current, "wind_direction_10m");
    w->wind_gusts_x10 = field_x10(current, "wind_gusts_10m");
    w->utc_offset_seconds = field_int(json, "utc_offset_seconds");
    (void)field_string(current, "time", w->observation_time, sizeof(w->observation_time));
    (void)daily_string(daily, "time", w->day_date, sizeof(w->day_date));
    (void)daily_number(daily, "temperature_2m_min", &w->today_low_x10, false);
    (void)daily_number(daily, "temperature_2m_max", &w->today_high_x10, false);
    (void)daily_number(daily, "precipitation_probability_max", &w->rain_chance, true);
    (void)daily_number(daily, "uv_index_max", &w->uv_index_x10, false);
    if (daily_number(daily, "daylight_duration", &daylight_secs, true))
        w->daylight_minutes = (daylight_secs + 30) / 60;
    if (daily_string(daily, "sunrise", sunrise_iso, sizeof(sunrise_iso)))
        hhmm_from_iso(w->sunrise, sunrise_iso);
    if (daily_string(daily, "sunset", sunset_iso, sizeof(sunset_iso)))
        hhmm_from_iso(w->sunset, sunset_iso);
    w->valid = (w->temperature_x10 != DATA_MISSING && w->weather_code != DATA_MISSING);
    return w->valid;
}

bool air_parse(const char *json, air_data_t *a)
{
    const char *current;
    air_data_clear(a);
    current = member(json, "current");
    if (!current) return false;
    a->us_aqi = field_int(current, "us_aqi");
    a->pm2_5_x10 = field_x10(current, "pm2_5");
    a->pm10_x10 = field_x10(current, "pm10");
    (void)field_string(current, "time", a->observation_time, sizeof(a->observation_time));
    a->valid = (a->us_aqi != DATA_MISSING || a->pm2_5_x10 != DATA_MISSING);
    return a->valid;
}

const char *weather_description(int c)
{
    if (c == 0) return "Clear sky";
    if (c == 1) return "Mainly clear";
    if (c == 2) return "Partly cloudy";
    if (c == 3) return "Overcast";
    if (c == 45 || c == 48) return "Fog";
    if (c >= 51 && c <= 57) return "Drizzle";
    if (c >= 61 && c <= 67) return "Rain";
    if (c >= 71 && c <= 77) return "Snow";
    if (c >= 80 && c <= 82) return "Rain showers";
    if (c >= 85 && c <= 86) return "Snow showers";
    if (c == 95 || c == 96 || c == 99) return "Thunderstorm";
    return "Unknown conditions";
}

const char *aqi_description(int aqi)
{
    if (aqi < 0) return "Unavailable";
    if (aqi <= 50) return "Good";
    if (aqi <= 100) return "Moderate";
    if (aqi <= 150) return "Unhealthy for sensitive groups";
    if (aqi <= 200) return "Unhealthy";
    if (aqi <= 300) return "Very unhealthy";
    return "Hazardous";
}

const char *weather_tip(const weather_data_t *w, const air_data_t *a)
{
    if (a->valid && a->us_aqi > 150) return "Air is unhealthy; limit outdoor exertion.";
    if (w->weather_code >= 95) return "Thunderstorms possible: check conditions before heading out.";
    if (w->precipitation_x10 >= 5) return "Rain now: bring an umbrella.";
    if (w->rain_chance >= 60) return "Rain likely today: consider an umbrella.";
    if (w->temperature_x10 < 50) return "Cold outside: wear an extra layer.";
    if (w->temperature_x10 >= 300) return "Hot outside: stay hydrated.";
    if (w->wind_gusts_x10 >= 500) return "Strong wind gusts today.";
    return "Have a great day in Belgrade!";
}
