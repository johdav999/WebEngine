"""Capture rectangular emitters, contact occlusion and light clusters on Windows."""
import argparse
import json
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
from verify_windows_environment import read


def changes(first, second, threshold=8):
    assert first[:2] == second[:2]
    a, b = first[2], second[2]
    darker = brighter = 0
    for index in range(0, len(a), 3):
        delta = sum(b[index:index + 3]) - sum(a[index:index + 3])
        darker += delta < -threshold
        brighter += delta > threshold
    return {'darker': darker, 'brighter': brighter}


def capture(executable, directory, backend, name, mode, *flags):
    prefix = directory / f'{backend}-{name}'
    image = prefix.with_suffix('.ppm')
    previous = image.stat().st_mtime_ns if image.exists() else None
    command = [str(executable), '--backend', backend, '--lighting-detail', mode, '--capture', str(image), *flags]
    result = subprocess.run(command, capture_output=True, text=True, timeout=90, check=False)
    prefix.with_suffix('.log').write_text(result.stdout + result.stderr, encoding='utf-8')
    assert result.returncode == 0, (command, result.returncode, result.stdout, result.stderr)
    assert image.exists() and image.stat().st_mtime_ns != previous, (command, 'No fresh capture')
    report = json.loads(next(line for line in result.stdout.splitlines() if line.startswith('{"state"')))
    performance = report['performance']
    return read(image), performance.get('current', performance.get('counters', {}))


def compare(executable, directory, backend):
    def shot(name, mode, *flags):
        return capture(executable, directory, backend, name, mode, *flags)

    contact = {}
    for projection, flags in [('perspective', ()), ('orthographic', ('--lighting-detail-ortho',))]:
        ambient, off = shot(projection + '-ambient', 'contact', *flags)
        occluded, on = shot(projection + '-occluded', 'contact', *flags, '--ambient-occlusion')
        contrast = changes(ambient, occluded)
        assert off['screenSpaceAmbientOcclusionPasses'] == 0 and on['screenSpaceAmbientOcclusionPasses'] == 1, (off, on)
        assert contrast['darker'] > 400 and contrast['brighter'] < 30, (backend, projection, contrast)
        contact[projection] = contrast

    rectangle, _ = shot('rectangle', 'rectangle')
    point, _ = shot('point', 'point')
    back, _ = shot('backface', 'backface')
    spread = changes(point, rectangle)
    sidedness = changes(back, rectangle)
    assert spread['darker'] > 500 and spread['brighter'] > 500, (backend, spread)
    assert sidedness['brighter'] > 2000 and sidedness['darker'] < 30, (backend, sidedness)
    width, height, pixels = rectangle
    origin = (height // 2) * width * 3
    profile = {'center': pixels[origin + (width // 2) * 3],
               'peak': max(pixels[origin + int(width * .2) * 3:origin + int(width * .8) * 3:3])}
    assert profile['center'] >= .95 * profile['peak'], (backend, profile)

    legacy, baseline = shot('many-lights-legacy', 'many-lights')
    clustered, enabled = shot('many-lights-clustered', 'many-lights', '--clustered-lighting')
    coverage = changes(legacy, clustered)
    if backend == 'd3d12':
        assert baseline['clusteredLightingViews'] == 0 and baseline['clusteredAdditionalLights'] == 0, baseline
        assert enabled['clusteredLightingViews'] == 1 and enabled['clusteredAdditionalLights'] == 56, enabled
        assert coverage['brighter'] > 25000 and coverage['darker'] < 30, coverage
        right, top = int(clustered[0] * .92), int(clustered[1] * .18)
        upper_mask = (top * clustered[0] + right) * 3
        red, green, blue = clustered[2][upper_mask:upper_mask + 3]
        assert green > max(red, blue) + 10, (red, green, blue)
    else:
        assert legacy == clustered, coverage
    return {'contact': contact, 'spread': spread, 'sidedness': sidedness, 'profile': profile,
            'clusteredCoverage': coverage}


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('executable', type=Path)
    parser.add_argument('--evidence', type=Path, default=Path('build/evidence/lighting-detail-windows'))
    parser.add_argument('--backend', choices=('dawn', 'd3d12'))
    args = parser.parse_args()
    args.evidence.mkdir(parents=True, exist_ok=True)
    results = {backend: compare(args.executable.resolve(), args.evidence.resolve(), backend)
               for backend in ((args.backend,) if args.backend else ('dawn', 'd3d12'))}
    text = json.dumps(results, indent=2)
    (args.evidence / f'results-{args.backend or "windows"}.json').write_text(text + '\n', encoding='utf-8')
    print(text)
