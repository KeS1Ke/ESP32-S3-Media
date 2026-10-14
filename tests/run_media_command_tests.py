"""Build and run the media command FIFO contracts on Windows."""
from pathlib import Path
import datetime
import os
import subprocess
import sys


def run(args, log):
    result = subprocess.run(args, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    text = result.stdout.decode('utf-8', errors='replace')
    log.write_text(text, encoding='utf-8')
    if result.returncode:
        print(text)
        raise SystemExit(f'{log.name}: exit {result.returncode}')
    return text


def find_vcvars():
    vcvars = os.environ.get('BX3_VCVARS')
    if not vcvars:
        vswhere = Path(os.environ.get('ProgramFiles(x86)', r'C:\Program Files (x86)')) / 'Microsoft Visual Studio/Installer/vswhere.exe'
        if vswhere.exists():
            install = subprocess.check_output([str(vswhere), '-latest', '-products', '*', '-requires', 'Microsoft.VisualStudio.Component.VC.Tools.x86.x64', '-property', 'installationPath']).decode().strip()
            if install:
                vcvars = str(Path(install) / 'VC/Auxiliary/Build/vcvars64.bat')
    if not vcvars or not Path(vcvars).is_file():
        raise SystemExit('Set BX3_VCVARS to an installed vcvars64.bat.')
    return vcvars


def main():
    if os.name != 'nt':
        raise SystemExit('The harness drives MSVC through cmd; run on Windows.')
    root = Path(__file__).resolve().parents[1]
    work = root / '.artifacts/media-command-tests' / datetime.datetime.now().strftime('%Y%m%d_%H%M%S')
    work.mkdir(parents=True)
    (work / 'obj').mkdir()
    vcvars = find_vcvars()

    media = root / 'components/media'
    rsp = work / 'core.rsp'
    rsp.write_text('\n'.join(['/nologo', '/std:c17', '/W4', '/WX', '/Od', f'/I"{media / "src"}"', f'/Fo:"{work / "obj"}\\\\"', f'/Fe:"{work / "test_media_command_queue.exe"}"', f'"{root / "tests/test_media_command_queue.c"}"', f'"{media / "src/media_command_queue.c"}"']), encoding='utf-8')
    batch = work / 'build.bat'
    batch.write_text('@echo off\nchcp 65001 >nul\ncall "' + vcvars + '" >nul\ncl @"' + str(rsp) + '"\nexit /b %errorlevel%\n', encoding='utf-8')
    run(['cmd', '/c', str(batch)], work / 'core-build.log')

    run([str(work / 'test_media_command_queue.exe')], work / 'core.log')
    print('MEDIA_COMMAND_TESTS_PASS (9 queue contracts)')
    print(f'Logs: {work}')


if __name__ == '__main__':
    main()
