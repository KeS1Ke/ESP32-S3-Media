"""Real reminder protocol/mailbox/tone and HTTP guards on the host, no ESP board.
Requires CJSON_SRC (or IDF_PATH), Python 3 and a C17 compiler.
"""
from pathlib import Path
import os
import subprocess
import tempfile
from run_voice_tests import ROOT, CC, function
from run_remote_tests import server_source


def main():
    cjson = Path(os.environ['CJSON_SRC']) if os.environ.get('CJSON_SRC') else Path(os.environ['IDF_PATH'])/'components/json/cJSON'
    with tempfile.TemporaryDirectory(prefix='box3-reminder-') as directory:
        work = Path(directory)
        (work/'freertos').mkdir()
        (work/'freertos/FreeRTOS.h').write_text('''#pragma once
typedef int portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(p) ((void)(p))
#define portEXIT_CRITICAL(p) ((void)(p))
''')
        include = [work, cjson, ROOT/'components/remote_control/include', ROOT/'components/remote_control/src', ROOT/'components/media/src']
        core = [ROOT/'components/remote_control/src/remote_reminder.c', cjson/'cJSON.c']
        def build(name, sources):
            subprocess.run([CC, '-std=c17', '-Wall', '-Wextra', '-Werror', '-Wno-unused-function',
                *['-I'+str(p) for p in include], *map(str, sources), '-o', str(work/name)], check=True)
            subprocess.run([str(work/name)], check=True)
        build('core', [ROOT/'tests/test_reminder.c', ROOT/'components/media/src/notification_tone.c', *core])
        # Use the same production HTTP/pairing stubs as the remote-control suite.
        source = server_source().split('int main(void){', 1)[0]
        source = source.replace('static void remote_reminder_clear(void){}', '')
        source = '#include "remote_reminder.h"\n' + source
        source += '\n' + function('components/remote_control/src/remote_control.c', 'reminder')
        source += r'''
int main(void) {
    const char *body="{\"version\":1,\"type\":\"task.completed\",\"id\":\"http-1\",\"title\":\"Done\",\"message\":\"All checks passed\",\"sound\":true}";
    httpd_req_t r=request(body);
    reminder(&r);assert(!strcmp(r.code,"401 Unauthorized") && r.offset==0);
    status.enabled=status.running=status.paired=true;strcpy(token,"0123456789abcdef0123456789abcdef");
    const char *auth="Bearer 0123456789abcdef0123456789abcdef";
    r=request(body);r.auth=auth;r.host="evil.example";reminder(&r);assert(!strcmp(r.code,"403 Forbidden"));
    r=request(body);r.auth=auth;r.origin="http://evil.example";reminder(&r);assert(!strcmp(r.code,"403 Forbidden"));
    r=request(body);r.auth=auth;r.recv_limit=7;reminder(&r);assert(!strcmp(r.code,"202 Accepted"));
    r=request(body);r.auth=auth;reminder(&r);assert(strstr(r.response,"\"duplicate\":true"));
    remote_reminder_t item;assert(remote_reminder_take(&item));assert(!remote_reminder_take(&item));
    r=request("{}");r.auth=auth;reminder(&r);assert(!strcmp(r.code,"400 Bad Request"));
    r=request(body);r.auth=auth;r.recv_limit=-1;reminder(&r);assert(!strcmp(r.code,"408 Request Timeout"));
    r=request(body);r.auth=auth;revoke_on_read=true;reminder(&r);assert(!strcmp(r.code,"401 Unauthorized"));
    revoke_on_read=false;status.enabled=true;
    assert(remote_reminder_parse(body,strlen(body),&item));strcpy(item.id,"pending");
    assert(remote_reminder_submit(&item)==REMINDER_ACCEPTED);
    remote_control_enable(false);assert(!remote_reminder_take(&item));
    r=request(body);r.auth=auth;reminder(&r);assert(!strcmp(r.code,"401 Unauthorized"));
    puts("reminder HTTP authentication, revocation, timeout and duplicate delivery passed");
    return 0;
}
'''
        path = work/'http.c'
        path.write_text(source)
        build('http', [path, ROOT/'components/remote_control/src/remote_protocol.c', *core])
        # Exercise the real output loop: a chime must not consume paused music,
        # and active music must keep flowing through the same DMA writer.
        output = r'''
#include "notification_tone.h"
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <setjmp.h>
#include <stdio.h>
#define EXT_RAM_BSS_ATTR
#define AUDIO_STAGE_BYTES 8192
#define pdTRUE 1
#define portMAX_DELAY 0
#define pdMS_TO_TICKS(ms) (ms)
static bool ready=true,out_active,pending;
static void *tx=(void *)1,*pcm_ring=(void *)1;
static int reads,writes;
static bool heard;
static jmp_buf done;
static bool notification_take(void){bool value=pending;pending=false;return value;}
static void xTaskNotifyWait(int a,int b,void *c,int d){(void)a;(void)b;(void)c;(void)d;longjmp(done,1);}
static size_t xStreamBufferReceive(void *ring,void *out,size_t bytes,int timeout){
    (void)ring;(void)timeout;++reads;int16_t *samples=out;
    for(size_t i=0;i<bytes/sizeof(int16_t);++i)samples[i]=1000;
    return bytes;
}
static bool dma_feed(const int16_t *pcm,size_t bytes){
    ++writes;for(size_t i=0;i<bytes/sizeof(int16_t);++i)if(pcm[i]!=(out_active?1000:0))heard=true;
    if(out_active && writes==16)longjmp(done,1);
    return true;
}
'''
        output += function('components/media/src/audio_out.c', 'audio_out_task')
        output += r'''
int main(void){
    pending=true;
    if(!setjmp(done))audio_out_task(NULL);
    assert(writes>0 && reads==0 && heard && !out_active);
    writes=reads=0;heard=false;out_active=true;pending=true;
    if(!setjmp(done))audio_out_task(NULL);
    assert(writes==16 && reads==16 && heard && out_active);
    puts("real audio loop: chime while paused preserves PCM; active playback continues");
    return 0;
}
'''
        audio = work/'audio.c'
        audio.write_text(output)
        build('audio', [audio, ROOT/'components/media/src/notification_tone.c'])


if __name__ == '__main__':
    main()
