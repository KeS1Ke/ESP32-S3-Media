#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    bool (*current)(uint32_t session);
    void (*listening)(uint32_t session);
    bool (*dispatch)(uint32_t session, int id);
    esp_err_t (*stop_input)(void);
} voice_session_hooks_t;

esp_err_t voice_session_run(uint32_t session, const voice_session_hooks_t *hooks);

#ifdef __cplusplus
}
#endif
