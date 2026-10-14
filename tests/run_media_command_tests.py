"""Build and run the real host media command contracts on Windows."""
from pathlib import Path
import datetime
import importlib.util
import os
import shutil
import struct
import subprocess
import sys
import wave


def run(args, log):
    result = subprocess.run(args, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    text = result.stdout.decode('utf-8', errors='replace')
    log.write_text(text, encoding='utf-8')
    if result.returncode:
        print(text)
        raise SystemExit(f'{log.name}: exit {result.returncode}')
    return text


def main():
    if os.name != 'nt':
        raise SystemExit('The integration harness uses Win32 events; run on Windows.')
    root = Path(__file__).resolve().parents[1]
    work = root / '.artifacts/media-command-tests' / datetime.datetime.now().strftime('%Y%m%d_%H%M%S')
    work.mkdir(parents=True)
    (work / 'obj').mkdir()
    vcvars = os.environ.get('BX3_VCVARS')
    if not vcvars:
        vswhere = Path(os.environ.get('ProgramFiles(x86)', r'C:\Program Files (x86)')) / 'Microsoft Visual Studio/Installer/vswhere.exe'
        if vswhere.exists():
            install = subprocess.check_output([str(vswhere), '-latest', '-products', '*', '-requires', 'Microsoft.VisualStudio.Component.VC.Tools.x86.x64', '-property', 'installationPath']).decode().strip()
            if install:
                vcvars = str(Path(install) / 'VC/Auxiliary/Build/vcvars64.bat')
    if not vcvars or not Path(vcvars).is_file():
        raise SystemExit('Set BX3_VCVARS to an installed vcvars64.bat.')
    lvgl = root / 'managed_components/lvgl__lvgl'
    if not lvgl.is_dir():
        raise SystemExit('Build the ESP-IDF project first to obtain the pinned LVGL headers.')

    generator = root / 'simulator/gen_assets.py'
    sys.path.insert(0, str(generator.parent))
    spec = importlib.util.spec_from_file_location('box3_test_assets', generator)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    asset_root = work / 'asset-source'
    for _symbol, source, _expected in module.PAIRS:
        relative = source.relative_to(root)
        target = asset_root / relative
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(source, target)
    copied_generator = asset_root / 'simulator/gen_assets.py'
    copied_generator.parent.mkdir(parents=True, exist_ok=True)
    shutil.copy2(generator, copied_generator)
    shutil.copy2(generator.parent / 'sim_paths.py', copied_generator.parent / 'sim_paths.py')
    marker = asset_root / 'components/ui/src/ui_state.c'
    marker.parent.mkdir(parents=True, exist_ok=True)
    shutil.copy2(root / 'components/ui/src/ui_state.c', marker)
    run([sys.executable, str(copied_generator)], work / 'assets.log')

    card = work / 'card'
    music = card / 'MUSIC'
    pictures = card / 'PICTURE'
    music.mkdir(parents=True)
    pictures.mkdir()
    for i in range(5):
        with wave.open(str(music / f'{i:02d}.wav'), 'wb') as stream:
            stream.setnchannels(1)
            stream.setsampwidth(2)
            stream.setframerate(8000)
            stream.writeframes(bytes(8000 * 2 * 30))
    for i, color in enumerate([(0, 0, 255), (0, 255, 0), (255, 0, 0)]):
        pixels = bytes(color) * 16 * 16
        bmp = struct.pack('<2sIHHI', b'BM', 54 + len(pixels), 0, 0, 54)
        bmp += struct.pack('<IiiHHIIIIII', 40, 16, 16, 1, 24, 0, len(pixels), 2835, 2835, 0, 0)
        (pictures / f'{i:02d}.bmp').write_bytes(bmp + pixels)

    here = root / 'simulator'
    media = root / 'components/media'
    sources = [root / 'tests/test_media_commands.c', here / 'host/host_media.c', here / 'host/host_audio_stub.c', here / 'sim_vfs.c', asset_root / 'simulator/host_assets.c']
    # camera_control.c / host_camera.c come with #5; host_media.c (integrated)
    # calls media_camera_control_init/poll, so the harness must build them too,
    # exactly like simulator/build_sim.bat.
    sources += [here / 'host/host_camera.c']
    sources += [media / p for p in ['src/audio_dec.c', 'src/picture.c', 'src/text_draw.c', 'src/media_command_queue.c', 'src/camera_control.c', 'third_party/pngle/pngle.c', 'third_party/pngle/miniz.c', 'third_party/tjpgd/tjpgd.c']]
    includes = [here, here / 'shim', here / 'host', lvgl, lvgl / 'src', root / 'components/board/include', root / 'components/camera/include', media / 'include', media / 'src', media / 'third_party', media / 'third_party/font', media / 'third_party/pngle', media / 'third_party/tjpgd']
    rsp = work / 'host.rsp'
    args = ['/nologo', '/std:c17', '/O2', '/Gy', '/W3', '/MD', '/utf-8', '/D_CRT_SECURE_NO_WARNINGS', f'/Fe:"{work / "test_media_commands.exe"}"', f'/Fo:"{work / "obj"}\\\\"', f'/FI"{here / "sim_vfs_prefix.h"}"']
    args += [f'/I"{p}"' for p in includes] + [f'"{p}"' for p in sources] + ['/link', '/OPT:REF']
    rsp.write_text('\n'.join(args), encoding='utf-8')
    batch = work / 'build.bat'
    batch.write_text('@echo off\nchcp 65001 >nul\ncall "' + vcvars + '" >nul\ncl @"' + str(rsp) + '"\nexit /b %errorlevel%\n', encoding='utf-8')
    run(['cmd', '/c', str(batch)], work / 'host-build.log')

    core_rsp = work / 'core.rsp'
    core_rsp.write_text('\n'.join(['/nologo', '/std:c17', '/W4', '/WX', '/Od', f'/I"{media / "src"}"', f'/Fo:"{work / "obj"}\\\\"', f'/Fe:"{work / "test_media_command_queue.exe"}"', f'"{root / "tests/test_media_command_queue.c"}"', f'"{media / "src/media_command_queue.c"}"']), encoding='utf-8')
    batch.write_text('@echo off\nchcp 65001 >nul\ncall "' + vcvars + '" >nul\ncl @"' + str(core_rsp) + '"\nexit /b %errorlevel%\n', encoding='utf-8')
    run(['cmd', '/c', str(batch)], work / 'core-build.log')
    run([str(work / 'test_media_command_queue.exe')], work / 'core.log')
    print('PASS queue contracts (9)')
    for case in ['default', 'mixed', 'full', 'gallery', 'peek', 'hidden']:
        argv = [str(work / 'test_media_commands.exe'), str(card)]
        if case != 'default':
            argv.append(case)
        run(argv, work / f'{case}.log')
        print(f'PASS {case}')
    seed = work / 'insertion-seed'
    destination = work / 'inserted-card'
    assert seed.resolve().is_relative_to(work.resolve()) and destination.resolve().is_relative_to(work.resolve())
    shutil.copytree(card, seed)
    run([str(work / 'test_media_commands.exe'), str(destination), 'nocard', str(seed)], work / 'nocard.log')
    print('PASS nocard')
    print('MEDIA_COMMAND_TESTS_PASS (9 queue contracts + 7 host scenarios)')
    print(f'Logs: {work}')


if __name__ == '__main__':
    main()
