"""Capture and verify the material gallery on both native backends (Pillow required).

python tools/verify_windows_material_delivery.py build/windows/Release/webengine_lighting_windows.exe H:/material-evidence
"""
from pathlib import Path
import argparse
import json
import subprocess
from PIL import Image, ImageChops, ImageStat


def delta(a, b, slot):
    x = int((slot % 4 - 1.5) * 3.1 / 14.4 * 1024 + 512)
    y = 201 if slot < 4 else 439
    box = (x - 70, y - 70, x + 70, y + 70)
    return sum(ImageStat.Stat(ImageChops.difference(a.crop(box), b.crop(box))).mean) / 3


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('executable', type=Path)
    parser.add_argument('evidence', type=Path)
    parser.add_argument('--backend', choices=('both', 'dawn', 'd3d12'), default='both')
    args = parser.parse_args()
    executable, evidence = args.executable.resolve(), args.evidence.resolve()
    evidence.mkdir(parents=True, exist_ok=True)
    report = {'passed': False, 'backends': {}}
    for backend in ('dawn', 'd3d12') if args.backend == 'both' else (args.backend,):
        images, diagnostics = {}, {}
        for name, mode, time, maps in [('disabled', 'disabled', 0, False), ('enabled', 'enabled', 0, False),
                                       ('animated', 'enabled', 1, False), ('maps', 'enabled', 0, True),
                                       ('flat', 'flat', 0, False), ('bump', 'bump', 0, False),
                                       ('parallax', 'parallax', 0, False)]+[
                                           (mode,mode,0,False) for mode in ('lens-neutral','focus','camcorder','dreamscape','custom-lens')]+[
                                           ('inset-neutral','lens-neutral',0,True),('inset-custom','custom-lens',0,True)]:
            output = evidence / f'{backend}-{name}.ppm'
            command = [str(executable), '--backend', backend, '--material-delivery',
                       mode, '--material-time', str(time), '--capture', str(output)]
            if maps:
                command.append('--material-maps')
            run = subprocess.run(command, cwd=executable.parent, capture_output=True, text=True, timeout=120)
            (evidence / f'{backend}-{name}.log').write_text(run.stdout + '\n' + run.stderr, encoding='utf-8')
            if run.returncode or not output.is_file():
                raise RuntimeError(f'{backend}/{name} failed ({run.returncode}): {run.stderr[-2000:]}')
            diagnostics[name] = json.loads(next(line for line in run.stdout.splitlines() if line.startswith('{"materialDelivery"')))
            images[name] = Image.open(output).convert('RGB')
            images[name].save(output.with_suffix('.png'))
            print(f'{backend} {name} captured', flush=True)
        features = ('clearcoat', 'glass', 'subsurface', 'foliage', 'sheen', 'anisotropy', 'uv', 'wind')
        metrics = {feature: delta(images['enabled' if feature == 'uv' else 'disabled'],
                                   images['animated' if feature == 'uv' else 'enabled'], slot)
                   for slot, feature in enumerate(features)}
        map_metrics = {feature: delta(images['enabled'], images['maps'], slot)
                       for slot, feature in enumerate(features[:6])}
        for mode, previous in [('bump','flat'),('parallax','bump')]:
            center = (400,220,624,420)
            diff = ImageChops.difference(images[mode].crop(center), images[previous].crop(center))
            metrics[mode] = sum(ImageStat.Stat(diff).mean)/3
            if metrics[mode] < 2:
                raise RuntimeError(f'{backend}: {mode} tile comparison failed ({metrics[mode]})')
        neutral=images['lens-neutral']
        inset_diff=ImageChops.difference(images['inset-neutral'],images['inset-custom'])
        if not inset_diff.crop((0,0,510,640)).getbbox() or inset_diff.crop((514,0,1024,640)).getbbox():
            raise RuntimeError(f'{backend}: later neutral inset did not preserve its own lens')
        for mode in ('camcorder','dreamscape','custom-lens','focus'):
            difference=ImageChops.difference(neutral,images[mode])
            left=sum(ImageStat.Stat(difference.crop((220,230,390,410))).mean)/3
            right=sum(ImageStat.Stat(difference.crop((640,230,810,410))).mean)/3
            if right<1 or (mode=='focus' and left>1):
                raise RuntimeError(f'{backend}: {mode} comparison failed ({left}, {right})')
            metrics[mode]=right
        for feature, value in {**metrics, **{f'{key}-map': value for key, value in map_metrics.items()}}.items():
            if value < .05:
                raise RuntimeError(f'{backend}: {feature} has no visible effect ({value})')
        report['backends'][backend] = {'diagnostics': diagnostics, 'featureDelta': metrics, 'mapDelta': map_metrics}
    report['passed'] = True
    (evidence / 'report.json').write_text(json.dumps(report, indent=2), encoding='utf-8')
    print('Native material delivery visual checks passed', flush=True)


if __name__ == '__main__':
    main()
