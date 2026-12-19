"""Compare matched D3D12 temporal resolves against a 2x-per-axis reference."""
import argparse
import json
import os
from pathlib import Path
import subprocess

import numpy as np
from PIL import Image, ImageDraw


def read_frames(folder, reference):
    images = []
    for frame in range(384, 432, 6):
        with Image.open(folder / f'frame-{frame}.ppm') as image:
            expected = (960, 640) if reference else (480, 320)
            if image.size != expected:
                raise ValueError(f'{folder}: unexpected capture extent {image.size}')
            images.append(np.asarray(image.convert('RGB').resize((480, 320), Image.Resampling.BOX)))
    return np.stack(images).astype(np.float32)


def compare(executable, output, analyze_only, diagonal, check_quality):
    modes = ['baseline', 'scalar', 'linalg', 'reference']
    if not analyze_only or (output / 'auto/state.json').exists():
        modes.insert(3, 'auto')
    images = {}
    summary = {}
    for mode in modes:
        folder = output / mode
        if not analyze_only:
            args = [str(executable), '--backend', 'd3d12', '--temporal-pan', str(folder)]
            if mode == 'reference':
                args.append('--pan-reference')
            if diagonal:
                args.append('--pan-diagonal')
            setting = mode if mode in ('auto', 'scalar', 'linalg') else 'off'
            subprocess.run(args, env={**os.environ, 'WEBENGINE_D3D12_TAAU': setting}, check=True, timeout=160)
        state = json.loads((folder / 'state.json').read_text())
        extent = (960, 640) if mode == 'reference' else (322, 215)
        if (state['width'], state['height']) != extent or state['adapter']['software']:
            raise RuntimeError(f'{mode}: unexpected rendering configuration {state}')
        effective = state.get('neuralTaau')
        if mode == 'scalar' and effective != 'scalar':
            raise RuntimeError(f'Scalar network did not execute: {effective}')
        if mode == 'linalg' and effective != 'linalg' and not (effective or '').startswith('fallback-'):
            raise RuntimeError(f'LinAlg request was not exercised: {effective}')
        profile = json.loads((folder / 'timing.json').read_text())['gpuProfile']
        if profile['windowSamples'] < 2:
            raise RuntimeError(f'{mode}: insufficient GPU timestamps')
        summary[mode] = dict(effective=effective, adapter=state['adapter']['device'],
                             gpuFrameMs=profile['frameMs'], samples=profile['windowSamples'])
        images[mode] = read_frames(folder, mode == 'reference')

    reference = images['reference']
    # Clear-color pixels newly uncovered between captures isolate color left
    # behind by moving silhouettes. Compare reference and candidate in RGB8.
    background = np.median(reference[0].reshape(-1, 3), axis=0)
    occupied = np.max(abs(reference-background), axis=-1) > 20
    clear = np.max(abs(reference-background), axis=-1) <= 1
    exposed = occupied[:-1] & clear[1:]
    if exposed.sum() < 100:
        raise RuntimeError('Insufficient newly uncovered pixels')
    for mode in modes[:-1]:
        residual = images[mode] - reference
        summary[mode].update(rgbMae=float(np.abs(residual).mean()),
                             exposedPixelMae=float(np.abs(residual[1:][exposed]).mean()),
                             temporalDeltaMae=float(np.abs(np.diff(residual, axis=0)).mean()),
                             exposedPixelCount=int(exposed.sum()))
    if summary['linalg']['effective'].startswith('fallback-'):
        summary['linalg']['matchesBaseline'] = bool(np.array_equal(images['linalg'], images['baseline']))
        if not summary['linalg']['matchesBaseline']:
            raise RuntimeError('Fallback frames differ from baseline')
    if 'auto' in images:
        expected = 'linalg' if summary['linalg']['effective'] == 'linalg' else 'scalar'
        if summary['auto']['effective'] != expected:
            raise RuntimeError(f'Auto did not select {expected}')
        summary['auto']['matchesSelectedShader'] = bool(np.array_equal(images['auto'], images[expected]))
        if not summary['auto']['matchesSelectedShader']:
            raise RuntimeError('Automatic selection produced different pixels from the selected shader')
    selected = ['reference', 'baseline', 'scalar']
    if summary['linalg']['effective'] == 'linalg':
        selected.append('linalg')
    sheet = Image.new('RGB', (320*len(selected), 342), '#17202b')
    draw = ImageDraw.Draw(sheet)
    for i, mode in enumerate(selected):
        frame = Image.fromarray(images[mode][0].astype(np.uint8))
        draw.text((i*320+8, 4), mode, fill='white')
        for row, y in enumerate((66, 202)):
            patch = frame.crop((160, y, 320, y+80)).resize((320,160), Image.Resampling.NEAREST)
            sheet.paste(patch, (320*i, 22+160*row))
    sheet.save(output / 'comparison.png')
    result = json.dumps(summary, indent=2)
    (output / 'summary.json').write_text(result+'\n')
    print(result)
    if check_quality:
        for mode in ('scalar', 'linalg', 'auto'):
            if mode not in summary or summary[mode]['effective'] not in ('scalar', 'linalg'):
                continue
            for metric in ('rgbMae', 'exposedPixelMae', 'temporalDeltaMae'):
                if summary[mode][metric] >= summary['baseline'][metric]:
                    raise RuntimeError(f'{mode}: {metric} failed to improve on ordinary TAAU')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('executable', type=Path)
    parser.add_argument('--output', type=Path, default=Path('build/evidence/neural-taau'))
    parser.add_argument('--analyze-only', action='store_true')
    parser.add_argument('--diagonal', action='store_true', help='Test a faster diagonal pan and stronger wind')
    parser.add_argument('--check-quality', action='store_true', help='Require lower errors than ordinary TAAU')
    args = parser.parse_args()
    compare(args.executable.resolve(), args.output.resolve(), args.analyze_only, args.diagonal, args.check_quality)
