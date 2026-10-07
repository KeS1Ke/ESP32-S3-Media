#pragma once

#include "board.h"

void ui_start(void);

void ui_on_key(board_key_t key, bool pressed);
void ui_keys_tick(void);
