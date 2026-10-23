#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#define WEATHER_DAYS 4
typedef struct {
    char date[11], week[2], dayweather[64], nightweather[64];
    char daytemp[12], nighttemp[12], daywind[32], nightwind[32], daypower[24], nightpower[24];
} weather_day_t;
typedef struct {
    char city[96], province[96], adcode[7], reporttime[20], forecast_time[20];
    char weather[64], temperature[12], humidity[12], winddirection[32], windpower[24];
    int day_count;
    weather_day_t days[WEATHER_DAYS];
} weather_data_t;
typedef struct {
    bool configured, busy, has_data, stale;
    char adcode[7];
    int error, api_code, http_status;
    uint32_t sequence, age_seconds;
    weather_data_t data;
} weather_status_t;
esp_err_t weather_init(void);
/* Empty key retains the saved key; adcode is always six decimal digits. */
esp_err_t weather_configure(const char *key, const char *adcode);
esp_err_t weather_clear(void);
esp_err_t weather_refresh(void);
void weather_snapshot(weather_status_t *out);
