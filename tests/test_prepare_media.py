"""Real FFmpeg conversion checks; FFMPEG may select a non-PATH executable."""
import importlib.util
import os
from pathlib import Path
import shutil
import struct
import subprocess
import tempfile
import unittest
import wave

spec = importlib.util.spec_from_file_location('prepare_media', Path(__file__).resolve().parents[1] / 'tools/prepare_media.py')
media = importlib.util.module_from_spec(spec)
spec.loader.exec_module(media)
FFMPEG = os.environ.get('FFMPEG') or shutil.which('ffmpeg')


@unittest.skipUnless(FFMPEG, 'Install FFmpeg or set FFMPEG to run conversion tests')
class ConversionTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)

    def ffmpeg(self, *args):
        subprocess.run([FFMPEG, '-hide_banner', '-loglevel', 'error', '-nostdin', *map(str, args)], check=True)

    def test_aac_to_pcm_and_no_overwrite(self):
        source, target = self.root / 'voice.m4a', self.root / 'voice.wav'
        self.ffmpeg('-f', 'lavfi', '-i', 'sine=frequency=440:duration=0.2', '-c:a', 'aac', source)
        media.convert(source, target, ffmpeg=FFMPEG)
        with wave.open(str(target)) as audio:
            self.assertEqual((audio.getnchannels(), audio.getsampwidth(), audio.getframerate()), (1, 2, 22050))
            self.assertGreater(audio.getnframes(), 0)
        original = target.read_bytes()
        with self.assertRaises(ValueError):
            media.convert(source, target, ffmpeg=FFMPEG)
        self.assertEqual(target.read_bytes(), original)

    def test_portrait_mp4_with_and_without_audio(self):
        for sound in (False, True):
            with self.subTest(sound=sound):
                source, target = self.root / f'clip{sound}.mp4', self.root / f'clip{sound}.avi'
                args = ['-f', 'lavfi', '-i', 'color=c=blue:size=120x240:rate=15:duration=0.3']
                if sound:
                    args += ['-f', 'lavfi', '-i', 'sine=duration=0.3', '-c:a', 'aac']
                self.ffmpeg(*args, '-c:v', 'mpeg4', source)
                media.convert(source, target, ffmpeg=FFMPEG, seconds=0.2)
                data = target.read_bytes()
                self.assertEqual(data[:4], b'RIFF')
                self.assertEqual(data[8:12], b'AVI ')
                fmt = data.index(b'strf') + 8
                self.assertEqual(struct.unpack_from('<ii', data, fmt + 4), (320, 240))
                self.assertEqual(data[fmt+16:fmt+20], b'MJPG')
                if sound:
                    audio_fmt = data.index(b'strf', fmt) + 8
                    self.assertEqual(struct.unpack_from('<HHI', data, audio_fmt), (1, 1, 22050))
                    self.assertEqual(struct.unpack_from('<H', data, audio_fmt+14)[0], 16)
                self.ffmpeg('-i', target, '-f', 'null', '-')

    def test_invalid_input_leaves_no_output(self):
        source, target = self.root / 'invalid.mp4', self.root / 'invalid.avi'
        source.write_bytes(b'not a video')
        with self.assertRaises(subprocess.CalledProcessError):
            media.convert(source, target, ffmpeg=FFMPEG)
        self.assertFalse(target.exists())
        self.assertEqual(list(self.root.iterdir()), [source])
        for seconds in (0, -1, float('nan'), float('inf')):
            with self.assertRaises(ValueError):
                media.convert(source, target, ffmpeg=FFMPEG, seconds=seconds)


if __name__ == '__main__':
    unittest.main()
