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


def compare_extended(shot):
    baseline, before = shot('many-lights-legacy', 'many-lights')
    lit, after = shot('many-lights-extended', 'many-lights', '--extended-local-lights')
    coverage = changes(baseline, lit)
    assert before['lights'] == 8 and after['lights'] == 32, (before, after)
    assert coverage['brighter'] > 5000 and coverage['darker'] < 30, coverage
    return {'baselineLights': before['lights'], 'extendedLights': after['lights'], 'coverage': coverage}


def compare(executable, directory, backend, extended_only=False):
    def shot(name, mode, *flags):
        return capture(executable, directory, backend, name, mode, *flags)

    if extended_only:
        assert backend == 'dawn'
        return {'extendedLighting': compare_extended(shot)}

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
    result = {'contact': contact, 'spread': spread, 'sidedness': sidedness, 'profile': profile,
              'clusteredCoverage': coverage}
    if backend == 'dawn':
        result['extendedLighting'] = compare_extended(shot)
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('executable', type=Path)
    parser.add_argument('--evidence', type=Path, default=Path('build/evidence/lighting-detail-windows'))
    parser.add_argument('--backend', choices=('dawn', 'd3d12'))
    parser.add_argument('--extended-only', action='store_true', help='Compare the optional Dawn light budget only')
    args = parser.parse_args()
    if args.extended_only and args.backend == 'd3d12':
        parser.error('--extended-only uses the Dawn backend')
    args.evidence.mkdir(parents=True, exist_ok=True)
    backends = (args.backend,) if args.backend else ('dawn',) if args.extended_only else ('dawn', 'd3d12')
    results = {backend: compare(args.executable.resolve(), args.evidence.resolve(), backend, args.extended_only)
               for backend in backends}
    text = json.dumps(results, indent=2)
    (args.evidence / f'results-{args.backend or ("dawn" if args.extended_only else "windows")}.json').write_text(text + '\n', encoding='utf-8')
    print(text)
