"""Explicit play waits for Audio; leaving pauses without decoding off-page."""
import tempfile
from pathlib import Path
from run_voice_tests import function, run

source = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#define EXT_RAM_BSS_ATTR
#define ESP_LOGW(...) ((void)0)
#define KIND_AUDIO 0
static int audio_state=1, audio_index, counts[]={3};
static char audio_detail[64];
static void *audio=(void *)1;
static bool audio_flush_pending;
static int audio_visible, audio_page_request;
static int pulls, writes;
static void set_audio_state(int state){audio_state=state;}
static bool open_audio_index(int index,bool flush){(void)index;(void)flush;return true;}
static int audio_file_pull(void *a,int16_t *pcm,int n,int *channels,int *hz)
{(void)a;(void)pcm;(void)n;++pulls;*channels=2;*hz=44100;return 1;}
static bool audio_file_finished(void *a){(void)a;return true;}
static void audio_hw_flush_output(void){}
static void audio_hw_write(int16_t *p,int frames,int channels,int hz)
{(void)p;(void)frames;(void)channels;(void)hz;++writes;}
'''
body = function('components/media/src/media.c', 'audio_slice')
source += body + r'''
int main(void){
 audio_page_request=1;audio_slice();assert(audio_state==1 && pulls==0 && writes==0);
 audio_visible=1;audio_page_request=0;audio_slice(); assert(audio_state==1 && pulls==1 && writes==1);
 audio_visible=0;audio_slice();assert(audio_state==2 && pulls==1 && writes==1);
 audio_state=2; audio_slice(); assert(pulls==1 && writes==1);
 audio_visible=1;audio_state=1; audio_slice(); assert(pulls==2 && writes==2);
 puts("PASS audio page: wait for navigation, leave pauses, resume decodes");
}
'''
with tempfile.TemporaryDirectory(prefix='box3-background-tests-') as directory:
    work=Path(directory); file=work/'background.c'; file.write_text(source)
    run(work,'background',[file])
