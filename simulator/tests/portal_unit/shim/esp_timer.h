/* Test-only esp_timer shim. The portal handler only needs the monotonic
 * microsecond clock, which the test drives explicitly. */
#pragma once

#include <stdint.h>

/* Monotonic microseconds since boot, implemented by portal_fakes.c. */
int64_t esp_timer_get_time(void);
