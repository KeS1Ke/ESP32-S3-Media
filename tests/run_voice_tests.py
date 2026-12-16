"""Build the production voice core, worker and media command FIFO."""
from pathlib import Path
import tempfile
from host_build import ROOT, run


def main():
    with tempfile.TemporaryDirectory(prefix='s3media-voice-tests-') as directory:
        work = Path(directory)
        src = ROOT / 'components/voice_control/src'
        queue = ROOT / 'components/media/src/media_command_queue.c'
        run(work, 'core', [ROOT / 'tests/test_voice_core.c', src / 'voice_pcm.c',
                           src / 'voice_policy.c', src / 'voice_model.c', queue],
            ['components/voice_control/src', 'components/media/src'])
        run(work, 'queue', [ROOT / 'tests/test_media_command_queue.c', queue], ['components/media/src'])
        print('PASS existing nine FIFO contracts', flush=True)
        run(work, 'lifecycle', [ROOT / 'tests/test_voice_lifecycle.c', src / 'voice_control.c'],
            ['tests/host_stubs', 'components/voice_control/include', 'components/voice_control/src',
             'components/media/include', 'components/camera/include', 'components/resource_guard/include'])


if __name__ == '__main__':
    main()
