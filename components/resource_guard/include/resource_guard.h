#pragma once
#include "esp_err.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef enum { RESOURCE_VOICE, RESOURCE_REMOTE } resource_feature_t;
esp_err_t resource_guard_init(void);
/* Worker-only: serialize large starts and check available memory.
   A successful begin must be paired with end on every success/error path. */
esp_err_t resource_guard_begin(resource_feature_t feature);
void resource_guard_end(void);
void resource_guard_log(const char *phase);
void resource_guard_boot_report(void);
#ifdef __cplusplus
}
#endif
