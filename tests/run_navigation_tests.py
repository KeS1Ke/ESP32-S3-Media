"""Back moves one level, including the Wi-Fi password editor."""
from pathlib import Path
import tempfile
from run_voice_tests import function, run

source = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
enum {PAGE_MENU,PAGE_HOME,PAGE_GALLERY,PAGE_AUDIO,PAGE_SETTINGS,PAGE_CAMERA,
      PAGE_WIFI,PAGE_PLANS,PAGE_USAGE,PAGE_WEATHER};
static int ui_page=PAGE_MENU;
static bool ui_rebuild_requested, editor;
static bool ui_wifi_back(void){if(!editor)return false;editor=false;return true;}
'''
source += function('components/ui/src/ui_state.c', 'ui_go_back')
source += r'''
int main(void){
 ui_go_back();assert(ui_page==PAGE_MENU&&!ui_rebuild_requested);
 ui_page=PAGE_WIFI;editor=true;ui_go_back();assert(ui_page==PAGE_WIFI&&!editor&&!ui_rebuild_requested);
 ui_go_back();assert(ui_page==PAGE_HOME&&ui_rebuild_requested);
 ui_go_back();assert(ui_page==PAGE_MENU);
 ui_page=PAGE_WEATHER;ui_go_back();assert(ui_page==PAGE_HOME);
 ui_page=PAGE_USAGE;ui_go_back();assert(ui_page==PAGE_PLANS);
 ui_go_back();assert(ui_page==PAGE_MENU);
 const int pages[]={PAGE_GALLERY,PAGE_AUDIO,PAGE_CAMERA,PAGE_HOME,PAGE_SETTINGS};
 for(unsigned i=0;i<sizeof(pages)/sizeof(pages[0]);++i){ui_page=pages[i];ui_go_back();assert(ui_page==PAGE_MENU);}
 puts("PASS navigation: editor -> Wi-Fi -> Setting -> menu; usage -> plans -> menu");
}
'''
with tempfile.TemporaryDirectory(prefix='box3-navigation-tests-') as directory:
    work=Path(directory); file=work/'navigation.c'; file.write_text(source)
    run(work,'navigation',[file])
