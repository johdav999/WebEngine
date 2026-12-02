"""Compare fixed gallery frames and verify TAAU input/output dimensions on both Windows renderers."""
import argparse
import json
from pathlib import Path
import subprocess

from PIL import Image, ImageChops, ImageStat


def capture(executable, folder, backend, scene, mode):
    path = folder / f"{backend}-{scene[0][2:]}-{mode}.ppm"
    args = [str(executable), "--backend", backend, *scene, "--screen-aa", mode, "--capture", str(path)]
    run = subprocess.run(args, capture_output=True, text=True, timeout=100)
    if run.returncode:
        raise RuntimeError(f"{args}\n{run.stdout}\n{run.stderr}")
    state = next(json.loads(line)["state"] for line in run.stdout.splitlines() if line.startswith("{"))
    if isinstance(state, str):
        state = json.loads(state)
    if scene[0] == "--temporal-motion":
        assert state["temporalMotionRigidDraws"] == 1 and state["temporalMotionSkinnedDraws"] == 1, state
    assert state["screenAntiAliasing"] == ("off", "fxaa", "taa", "taau").index(mode), state
    with Image.open(path) as image:
        assert image.size == (state["outputWidth"], state["outputHeight"]), state
        if mode == "taau":
            assert state["width"] < image.width and state["height"] < image.height, state
        else:
            assert (state["width"], state["height"]) == image.size, state
        return image.convert("RGB")


def motion(executable, folder, backend, mode):
    tracked = capture(executable, folder, backend, ("--temporal-motion", "tracked"), mode)
    tracked_path = folder / f"{backend}-temporal-motion-{mode}.ppm"
    tracked_path.replace(folder / f"{backend}-temporal-motion-{mode}-tracked.ppm")
    recreated = capture(executable, folder, backend, ("--temporal-motion", "new"), mode)
    tracked_path.replace(folder / f"{backend}-temporal-motion-{mode}-new.ppm")
    difference = ImageChops.difference(tracked, recreated)
    # Only history identity differs. The two independently moving objects occupy
    # opposite frame halves, so each must alter the resolved result.
    half = tracked.height // 2
    for top, bottom in ((0, half), (half, tracked.height)):
        delta = ImageStat.Stat(difference.crop((0, top, tracked.width, bottom)))
        assert max(delta.extrema[i][1] for i in range(3)) >= 2, (backend, mode, top, delta.extrema)
    print(backend, mode, "rigid and skeletal history changed both image halves", flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("--backend", choices=("dawn", "d3d12"))
    parser.add_argument("--motion-only", action="store_true")
    parser.add_argument("--evidence", type=Path, default=Path("build/evidence/screen-aa-windows"))
    args = parser.parse_args()
    args.evidence.mkdir(parents=True, exist_ok=True)
    for backend in ((args.backend,) if args.backend else ("dawn", "d3d12")):
        for mode in ("taa", "taau"):
            motion(args.executable.resolve(), args.evidence, backend, mode)
        if args.motion_only:
            continue
        for scene in (("--lighting-zone", "threshold"), ("--dynamic-gi", "baked")):
            original = capture(args.executable.resolve(), args.evidence, backend, scene, "off")
            for mode in ("fxaa", "taa", "taau"):
                image = capture(args.executable.resolve(), args.evidence, backend, scene, mode)
                difference = sum(ImageStat.Stat(ImageChops.difference(original, image)).mean) / 3
                assert .001 < difference < 8, (backend, scene, mode, difference)
                print(backend, scene[0], mode, image.size, round(difference, 4), flush=True)
