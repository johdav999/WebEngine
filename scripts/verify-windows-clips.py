"""Decode the controlled windows_clip_smoke fixture with FFmpeg and FFprobe."""

import array
import json
import math
from pathlib import Path
import subprocess
import sys


def binary(executable, *args):
    return subprocess.check_output([executable, *map(str, args)])


def probe(path, *args):
    return json.loads(binary('ffprobe', '-v', 'error', *args, '-of', 'json', path))


def crop(path, x, y):
    return binary('ffmpeg', '-v', 'error', '-i', path, '-map', '0:v:0',
                  '-vf', f'crop=8:8:{x}:{y},format=rgb24', '-fps_mode', 'passthrough', '-f', 'rawvideo', '-')


def verify(root):
    (path,) = list(root.glob('user/**/*.mp4'))
    metadata = probe(path, '-show_streams')
    video, audio = metadata['streams']
    assert (video['codec_name'], video['width'], video['height']) == ('h264', 1280, 720), video
    assert video['r_frame_rate'] == '30/1', video
    assert (audio['codec_name'], audio['channels'], audio['sample_rate']) == ('aac', 2, '48000'), audio
    times = probe(path, '-select_streams', 'v:0', '-show_frames',
                  '-show_entries', 'frame=best_effort_timestamp_time')['frames']
    rgb = crop(path, 996, 132)
    matte = crop(path, 32, 32)
    stride = 8 * 8 * 3
    assert len(rgb) // stride == len(times) and len(times) > 20, (len(rgb) // stride, len(times))
    assert max(matte) < 20, f'Unexpected matte {max(matte)}'
    colors = [(sum(rgb[i:i + stride:3]) / 64, sum(rgb[i + 2:i + stride:3]) / 64)
              for i in range(0, len(rgb), stride)]
    assert max(b - r for r, b in colors[:12]) > 120, colors[:12]
    red = next(i for i, (r, b) in enumerate(colors) if r - b > 120)
    audio_samples = array.array('f')
    audio_samples.frombytes(binary('ffmpeg', '-v', 'error', '-i', path, '-map', '0:a:0', '-ac', '1',
                                  '-ar', '48000', '-f', 'f32le', '-'))
    block = 480
    audible = next(i for i in range(0, len(audio_samples) - block, block)
                   if math.sqrt(sum(y * y for y in audio_samples[i:i + block]) / block) > .04)
    video_time = float(times[red]['best_effort_timestamp_time'])
    audio_time = audible / 48000
    sync_ms = abs(video_time - audio_time) * 1000
    assert sync_ms <= 120, (video_time, audio_time, sync_ms)
    assert not list(root.glob('**/.webengine-clip-*.tmp')), 'Temporary files remained after finalization/cancellation'
    return {'clip': path.name, 'videoFrames': len(times), 'durationSeconds': float(video['duration']),
            'rate': video['r_frame_rate'], 'colorChangeSeconds': video_time, 'toneOnsetSeconds': audio_time,
            'markerDeltaMs': round(sync_ms, 1), 'letterboxAndColor': True, 'stereoGameAudio': True}


if __name__ == '__main__':
    if len(sys.argv) < 2:
        sys.exit('Usage: python scripts/verify-windows-clips.py EVIDENCE_DIR [EVIDENCE_DIR ...]')
    for value in sys.argv[1:]:
        directory = Path(value)
        result = verify(directory)
        print(directory, json.dumps(result))
        (directory / 'media-report.json').write_text(json.dumps(result, indent=2) + '\n', encoding='utf-8')
