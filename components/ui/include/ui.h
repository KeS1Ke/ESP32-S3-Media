#pragma once

void ui_start(void);

/* Poll board_keys; default map K0=back, K1=prev, K2=next/confirm. */
void ui_keys_tick(void);
