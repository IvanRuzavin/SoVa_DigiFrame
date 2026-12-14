#ifndef BELGRADE_WEATHER_DATA_H
#define BELGRADE_WEATHER_DATA_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* All temperatures/decimal measurements are represented as tenths to avoid
 * float printf requirements on smaller embedded toolchains. -99999 = missing. */
#define DATA_MISSING (-99999)

typedef struct
{
    bool valid;
    int temperature_x10;
    int feels_like_x10;
    int relative_humidity;
    int weather_code;
    int is_day;
    int precipitation_x10;
    int cloud_cover;
    int pressure_x10;
    int wind_speed_x10;
    int wind_direction;
    int wind_gusts_x10;
    int today_low_x10;
    int today_high_x10;
    int rain_chance;
    int uv_index_x10;
    int daylight_minutes;
    int utc_offset_seconds; /* dynamic offset for Europe/Belgrade (DST-aware) */
    char observation_time[24];
    char day_date[16];
    char sunrise[8];
    char sunset[8];
} weather_data_t;

typedef struct
{
    bool valid;
    int us_aqi;
    int pm2_5_x10;
    int pm10_x10;
    char observation_time[24];
} air_data_t;

void weather_data_clear(weather_data_t *w);
void air_data_clear(air_data_t *a);
bool weather_parse(const char *json, weather_data_t *result);
bool air_parse(const char *json, air_data_t *result);
const char *weather_description(int weather_code);
const char *aqi_description(int us_aqi);
const char *weather_tip(const weather_data_t *w, const air_data_t *a);

#endif
