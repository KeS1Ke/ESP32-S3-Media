#pragma once

void ui_start(void);

/* Poll board_keys; page-aware short/long (~400 ms) dispatch. See ui_shell.c. */
void ui_keys_tick(void);
