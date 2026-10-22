#pragma once

#include <stdint.h>

void ui_start(uint32_t active_modules);

/* Poll board_keys; page-aware short/long (~400 ms) dispatch. See ui_shell.c. */
void ui_keys_tick(void);
