"""Production media guards used by the phone: exact deletion target and explicit video state."""
import subprocess
import tempfile
from pathlib import Path
from run_voice_tests import function

source=r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
static int held,command_mux;
#define portENTER_CRITICAL(p) do{(void)(p);assert(!held);held=1;}while(0)
#define portEXIT_CRITICAL(p) do{(void)(p);assert(held);held=0;}while(0)
enum {KIND_PICTURE,KIND_VIDEO};
enum {MEDIA_VIEW_PICTURE,MEDIA_VIEW_VIDEO};
enum {MEDIA_COMMAND_VIEW_DELETE};
static int media_ok=1,sd=1,view_armed=1,mode=MEDIA_VIEW_PICTURE,pending_delete,video_active,video_stop,video_pause,want_video;
static uint32_t view_epoch=4,want_video_epoch;
static int indexes[2],counts[2]={1,1};
typedef struct {char path[288];} entry_t;
static entry_t catalog[2]={{"/sdcard/PICTURE/a.jpg"}};
static char pending_delete_path[288];
static bool media_sd_ready(void){return sd;}
static entry_t *list_of(int kind){(void)kind;return catalog;}
static bool path_on_card(const char *path){return !strncmp(path,"/sdcard/",8);}
typedef struct {int kind,argument;uint32_t view_epoch;} media_command_t;
static struct {uint32_t dropped;} command_queue;
static bool queue_ok=true;
static int dropped_notes;
static bool media_command_queue_push(void *queue,media_command_t command){(void)queue;assert(held);assert(command.kind==MEDIA_COMMAND_VIEW_DELETE);return queue_ok;}
static void note_command_dropped(uint32_t dropped){(void)dropped;++dropped_notes;}
'''
for name in ('media_view_delete_target','media_view_delete_target_copy','media_video_control'):
    source+=function('components/media/src/media.c',name)
source+=r'''
int main(void){
 char target[288];media_view_delete_target_copy(target,sizeof(target));assert(!strcmp(target,catalog[0].path));
 assert(!media_view_delete_target("/sdcard/PICTURE/old.jpg")&&!pending_delete);
 assert(!media_view_delete_target("../../outside")&&!pending_delete);
 assert(media_view_delete_target(target)&&pending_delete);
 strcpy(catalog[0].path,"/sdcard/PICTURE/b.jpg");assert(!strcmp(pending_delete_path,target));
 assert(!media_view_delete_target(catalog[0].path));pending_delete=0;
 assert(!media_view_delete_target(target));
 queue_ok=false;assert(!media_view_delete_target(catalog[0].path)&&!pending_delete&&dropped_notes==1);queue_ok=true;
 media_view_delete_target_copy(target,2);assert(!target[0]);
 mode=MEDIA_VIEW_VIDEO;media_view_delete_target_copy(target,sizeof(target));assert(!target[0]);
 assert(media_video_control(true)&&want_video&&want_video_epoch==view_epoch);
 assert(media_video_control(true)&&want_video);assert(media_video_control(false)&&!want_video);
 video_active=1;assert(media_video_control(false)&&video_pause==1);
 assert(media_video_control(false)&&video_pause==1);assert(media_video_control(true)&&video_pause==0);
 video_active=0;assert(media_video_control(false)&&!want_video); /* Pause after end cannot restart. */
 sd=0;assert(!media_video_control(true));sd=1;
 mode=MEDIA_VIEW_PICTURE;assert(!media_video_control(true));
 assert(!held);puts("PASS phone media: exact path deletion, selection changes, queue rejection, inactive pause, repeated play/pause, startup lock and page/SD guards");
}
'''
if __name__=='__main__':
    with tempfile.TemporaryDirectory() as directory:
        path=Path(directory)/'media.c';binary=Path(directory)/'media';path.write_text(source)
        subprocess.run(['cc','-std=c17','-Wall','-Wextra','-Werror',str(path),'-o',str(binary)],check=True)
        subprocess.run([str(binary)],check=True)
