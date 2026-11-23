"""Compile production units for decoder portability and resource lifecycles."""
import os
import sys
import subprocess
from host_build import ROOT


def decoder_syntax():
    # Full production decoder translation units, host compiler and shared host
    # declaration stubs only. This does not compile or link ESP firmware.
    includes=[ROOT/'tests/host_stubs',ROOT/'components/media/src',ROOT/'components/media/include',ROOT/'components/camera/include',
              ROOT/'components/media/third_party',ROOT/'components/media/third_party/font',
              ROOT/'components/media/third_party/tjpgd',ROOT/'components/media/third_party/pngle']
    subprocess.run([os.environ.get('CC', 'cc'),'-std=gnu17','-fsyntax-only','-Werror=implicit-function-declaration','-Werror=incompatible-pointer-types',
                    *['-I'+str(x) for x in includes],
                    *[str(ROOT/'components/media/src'/x) for x in ['audio_dec.c','picture.c','text_draw.c']]],check=True)
    print('PASS host syntax: full audio/picture/text decoders with SDK declaration stubs',flush=True)

def main():
    decoder_syntax()
    for suite in ('run_settings_tests.py', 'run_camera_tests.py'):
        subprocess.run([sys.executable, str(ROOT / 'tests' / suite)], check=True)


if __name__ == '__main__':
    main()
