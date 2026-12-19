"""Check camera and GUI monitor pixels on native Dawn and direct D3D12."""

import argparse
import json
from pathlib import Path
import subprocess


def image_sampler(path):
    magic, size, maximum, data = path.read_bytes().split(b"\n", 3)
    width, height = map(int, size.split())
    assert magic == b"P6" and maximum == b"255" and len(data) == width * height * 3

    def white_text():
        # The left panel's text row sits on the clear color between the swatches and bar.
        for y in range(int(.475 * height), int(.555 * height)):
            for x in range(int(.03 * width), int(.47 * width)):
                offset = (y * width + x) * 3
                if all(value > 180 for value in data[offset:offset + 3]):
                    return True
        return False

    def check(x, y, expected):
        offset = (int(y * height) * width + int(x * width)) * 3
        rgb = tuple(data[offset:offset + 3])
        assert all(v > 180 if active else v < 65 for v, active in zip(rgb, expected)), (path, x, y, rgb)

    return check, white_text


def verify_image(path, upper):
    check, _ = image_sampler(path)
    fallback = (1, 1, 0)
    check(.5, .31, upper)
    check(.5, .69, fallback if upper == fallback else (0, 0, 1))
    check(.5, .5, fallback)
    check(.07, .16, (0, 0, 0))


def verify_gui_image(path, left, right):
    check, white_text = image_sampler(path)
    fallback = (1, 1, 0)
    check(.33, .40, left)
    check(.67, .40, right)
    check(.33, .68, fallback if left == fallback else (0, 0, 1))
    check(.67, .68, fallback if right == fallback else (1, 1, 1))
    check(.33, .32, fallback if left == fallback else (1, 1, 1))
    check(.33, .35, fallback if left == fallback else (0, 0, 0))  # Just beyond a clipped widget.
    check(.33, .63, (0, 0, 0))  # Mesh in front of the left GUI surface.
    check(.50, .12, (1, 1, 1))  # Separate screen-space GUI.
    assert white_text() == (left != fallback), path


def run(executable, output, backend):
    directory = output / backend
    result = subprocess.run([str(executable), "--backend", backend, "--smoke", str(directory)],
                            capture_output=True, text=True, timeout=120)
    if result.returncode:
        steps = ', '.join(line.partition(' ')[0] for line in result.stdout.splitlines() if ' {"' in line)
        raise RuntimeError(f"{backend} after [{steps}]: {result.stderr.strip()}")
    red, green, fallback = (1, 0, 0), (0, 1, 0), (1, 1, 0)
    expected = dict(live=red, frozen=red, refreshed=green, resized=green, removed=fallback,
                    restored=green, recovered=green)
    expected["recovery-fallback"] = fallback
    expected["camera-destroyed"] = fallback
    expected["window-resized"] = green
    gui_live, gui_updated, gui_fallback = (red, (0, 1, 1)), (green, (1, 0, 1)), (fallback, fallback)
    gui_expected = {"gui-live": (gui_live, 2), "gui-held": (gui_live, 0), "gui-refreshed": (gui_updated, 2),
                    "gui-removed": (gui_fallback, 0), "gui-restored": (gui_live, 2),
                    "gui-recovery-fallback": (gui_fallback, 0), "gui-recovered": (gui_updated, 2),
                    "gui-input-start": (gui_live, 2), "gui-input-activated": ((green, gui_live[1]), 2)}
    counters = {}
    for line in result.stdout.splitlines():
        name, _, stats = line.partition(" ")
        if name in expected or name in gui_expected:
            frame = json.loads(stats)
            counters[name] = frame["current" if backend == "dawn" else "counters"]
    for name, color in expected.items():
        verify_image(directory / f"{name}.ppm", color)
        refreshed = name not in ("frozen", "removed", "recovery-fallback", "camera-destroyed")
        assert counters[name]["renderSurfacePasses"] == int(refreshed), (backend, name, counters[name])
    assert counters["live"]["renderSurfaceBytes"] > counters["resized"]["renderSurfaceBytes"] > 0
    assert counters["window-resized"]["renderSurfaceBytes"] == counters["live"]["renderSurfaceBytes"]
    assert counters["removed"]["renderSurfaceBytes"] == 0
    assert counters["camera-destroyed"]["renderSurfaceBytes"] == 0
    for name, ((left, right), passes) in gui_expected.items():
        verify_gui_image(directory / f"{name}.ppm", left, right)
        assert counters[name]["renderSurfacePasses"] == passes, (backend, name, counters[name])
    assert counters["gui-live"]["renderSurfaceBytes"] == counters["gui-held"]["renderSurfaceBytes"] > 0
    assert counters["gui-removed"]["renderSurfaceBytes"] == 0
    print(f"{backend}: {len(expected) + len(gui_expected)} render surface pixel and counter cases passed")
    return {name: {key: frame[key] for key in ("renderSurfacePasses", "renderSurfaceBytes")}
            for name, frame in counters.items()}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("--evidence", type=Path, default=Path("build/evidence/render-surfaces"))
    parser.add_argument("--backend", choices=("dawn", "d3d12"))
    args = parser.parse_args()
    args.evidence.mkdir(parents=True, exist_ok=True)
    results = {backend: run(args.executable.resolve(), args.evidence.resolve(), backend)
               for backend in ((args.backend,) if args.backend else ("dawn", "d3d12"))}
    (args.evidence / "windows-results.json").write_text(json.dumps(results, indent=2) + "\n", encoding="utf-8")
