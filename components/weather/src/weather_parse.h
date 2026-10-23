#pragma once
#include "weather.h"
#include <stddef.h>
bool weather_valid_key(const char *key);
bool weather_valid_city(const char *city);
/* Strict bounded parse; failure never modifies out. api_code survives API errors. */
bool weather_parse(const char *json, size_t length, const char *city, bool forecast,
                   weather_data_t *out, int *api_code);
