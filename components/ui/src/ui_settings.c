#include "ui_priv.h"

/* Plan A: Settings merged into Home. Shell redirects PAGE_SETTINGS → PAGE_HOME
   and calls ui_create_home(); this stub stays so the simulate/IDF source lists
   keep compiling until they drop the file. */
void ui_create_settings(void)
{
    ui_create_home();
}
