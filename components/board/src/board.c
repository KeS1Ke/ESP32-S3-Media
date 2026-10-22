#include "board.h"
#include "board_internal.h"

void board_init(bool storage_enabled)
{
    board_io_init();
    board_keys_init();
    board_lcd_init(storage_enabled);
}
