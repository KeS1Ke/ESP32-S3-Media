#include "remote_protocol.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
int main(void)
{
    int value = -1;
    const char *names[] = {"play","pause","next","previous","voice_on","voice_off","capture"};
    remote_command_t cmds[] = {REMOTE_PLAY,REMOTE_PAUSE,REMOTE_NEXT,REMOTE_PREVIOUS,REMOTE_VOICE_ON,REMOTE_VOICE_OFF,REMOTE_CAPTURE};
    for (unsigned i = 0; i < sizeof(cmds)/sizeof(cmds[0]); ++i) assert(remote_parse(names[i],strlen(names[i]),&value)==cmds[i]);
    assert(remote_parse("volume=0",8,&value)==REMOTE_VOLUME && value==0);
    assert(remote_parse("volume=100",10,&value)==REMOTE_VOLUME && value==100);
    const char *bad[]={"", "delete", "reboot", "Play", "play\n", "volume=101", "volume=-1", "volume=", "volume=1.0", "volume=1x", "volume=1000"};
    for(unsigned i=0;i<sizeof(bad)/sizeof(bad[0]);++i) assert(remote_parse(bad[i],strlen(bad[i]),&value)==REMOTE_INVALID);
    assert(remote_parse("play\0pause",10,&value)==REMOTE_INVALID);
    assert(remote_parse(NULL,0,&value)==REMOTE_INVALID);
    assert(remote_equal("123456","123456",6));
    assert(!remote_equal("123456","123455",6));
    puts("PASS remote command allowlist, volume boundaries, embedded NUL and token comparison");
}
