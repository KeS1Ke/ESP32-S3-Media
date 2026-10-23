"""Compile the production QR payload builder without LVGL or hardware."""
import subprocess
import tempfile
from pathlib import Path
from run_voice_tests import function

source = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#define ESP_OK 0
typedef struct {bool enabled,running,paired;int error;char address[48],pin[7];} remote_status_t;
'''
source += function('components/ui/src/ui_home.c', 'remote_pairing_url')
source += r'''
int main(void){
 remote_status_t remote={.enabled=true,.running=true,.address="http://192.168.43.123:8080",.pin="123456"};
 char url[72];assert(remote_pairing_url(&remote,url,sizeof(url)));
 assert(!strcmp(url,"http://192.168.43.123:8080/#pair=123456"));
 strcpy(remote.pin,"654321");assert(remote_pairing_url(&remote,url,sizeof(url)));
 assert(strstr(url,"#pair=654321"));
 remote.paired=true;assert(!remote_pairing_url(&remote,url,sizeof(url))&&!url[0]);remote.paired=false;
 remote.enabled=false;assert(!remote_pairing_url(&remote,url,sizeof(url)));remote.enabled=true;
 remote.running=false;assert(!remote_pairing_url(&remote,url,sizeof(url)));remote.running=true;
 remote.error=1;assert(!remote_pairing_url(&remote,url,sizeof(url)));remote.error=0;
 remote.pin[0]=0;assert(!remote_pairing_url(&remote,url,sizeof(url)));
 strcpy(remote.pin,"12345x");assert(!remote_pairing_url(&remote,url,sizeof(url)));
 strcpy(remote.pin,"000000");assert(remote_pairing_url(&remote,url,sizeof(url)));
 assert(!remote_pairing_url(&remote,url,8)&&!url[0]);
 assert(!remote_pairing_url(&remote,url,0));
 remote.address[0]=0;assert(!remote_pairing_url(&remote,url,sizeof(url)));
 puts("PASS QR pairing URL: fragment credential, rotation, hidden after pairing/off, readiness, malformed PIN, bounded output");
}
'''

if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as directory:
        path = Path(directory)/'qr.c'
        binary = Path(directory)/'qr'
        path.write_text(source)
        subprocess.run(['cc','-std=c17','-Wall','-Wextra','-Werror',str(path),'-o',str(binary)],check=True)
        subprocess.run([str(binary)],check=True)
