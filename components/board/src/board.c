#include "board.h"
#include "board_internal.h"

void board_init(void)
{
    board_io_init();
    board_keys_init();
    board_lcd_init();
}
