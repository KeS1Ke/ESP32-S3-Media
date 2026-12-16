"""Build and test the firmware's Video key and paused volume units."""
from pathlib import Path
import tempfile
from host_build import ROOT, run


with tempfile.TemporaryDirectory(prefix='s3media-video-controls-') as directory:
    media = ROOT / 'components/media/src'
    ui = ROOT / 'components/ui/src'
    run(Path(directory), 'controls',
        [ROOT / 'tests/test_video_controls.c', ui / 'ui_video_keys.c',
         media / 'media_controls.c'],
        ['tests/host_stubs', 'components/board/include', 'components/media/include',
         'components/media/src', 'components/ui/src'])
    print('PASS video chords, volume admission and playback/pause volume updates')
