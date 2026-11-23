#pragma once

#define ESP_RST_PANIC 4
#define ESP_RST_TASK_WDT 6
#define ESP_RST_BROWNOUT 9

int esp_reset_reason(void);
void esp_restart(void);
