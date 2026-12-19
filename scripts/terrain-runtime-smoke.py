"""Verify runtime surface pages or joined water in the browser and desktop demos."""

import argparse
import io
import json
import os
from pathlib import Path
import subprocess

from PIL import Image, ImageChops


def compare(before_path, after_path):
    with Image.open(before_path) as first, Image.open(after_path) as second:
        before, after = first.convert("RGB"), second.convert("RGB")
        assert before.size == after.size
        # Ignore the desktop inspector and viewport edge controls.
        width, height = before.size
        crop = (round(width * .32), round(height * .22), round(width * .9), round(height * .85))
        delta = ImageChops.difference(before.crop(crop), after.crop(crop))
        changed = sum((r + g + b) > 24 for r, g, b in delta.getdata())
        assert changed > 200, f"Runtime surface changed only {changed} pixels"
        return changed


def browser(args):
    from playwright.sync_api import sync_playwright

    results = {}
    with sync_playwright() as playwright:
        chrome = playwright.chromium.launch(executable_path=os.environ.get("BROWSER_EXECUTABLE"))
        for backend in ("webgpu", "webgl2"):
            paths, samples, errors = [], [], []
            for enabled in (False, True):
                page = chrome.new_page(viewport={"width": 1230, "height": 850})
                page.on("pageerror", lambda error: errors.append(str(error)))
                page.route("https://fonts.googleapis.com/**", lambda route: route.fulfill(content_type="text/css", body=""))
                scene = "water" if args.joined_water else "terrain"
                flag = "joinedWater" if args.joined_water else "terrainRuntime"
                mode = f"&{flag}=1" if enabled else ""
                if args.joined_water:
                    mode += "&waterTest=1"
                page.goto(f"{args.url.rstrip('/')}/?scene={scene}&renderer={backend}{mode}")
                page.wait_for_function(
                    "document.body.dataset.engine === 'ready' && document.body.dataset.defaultModel === 'ready'",
                    timeout=60000,
                )
                assert page.evaluate("EngineQuality.snapshot().backend") == backend
                page.evaluate("Module._engine_pause(1)")
                if args.joined_water:
                    assert page.evaluate("Module._engine_water_interactions(0)") == 1
                    assert page.evaluate("Module._engine_water_time_set(0)") == 1
                else:
                    assert page.evaluate("Module._engine_terrain_view(1)") == 1
                    assert page.evaluate("Module._engine_terrain_detail(0,0,1,1)") == 1
                frames = page.evaluate("Number(document.body.dataset.frames)")
                page.wait_for_function("(frames) => Number(document.body.dataset.frames) > frames + 6", arg=frames)
                if not args.joined_water:
                    samples.append(page.evaluate("Module._engine_terrain_probe(5,4,0); engineTerrainSnapshot.ground.y"))
                path = args.evidence / f"{backend}-{'runtime' if enabled else 'base'}.png"
                Image.open(io.BytesIO(page.locator("#viewport").screenshot())).save(path)
                paths.append(path)
                page.close()
            assert not errors, errors
            results[backend] = {"changedPixels": compare(*paths)}
            if samples:
                assert abs(samples[0] - samples[1]) < 1e-5, samples
                results[backend]["groundY"] = samples[0]
        chrome.close()
    return results


def windows(args):
    results = {}
    for backend in ("dawn", "d3d12"):
        paths = []
        for enabled in (False, True):
            path = args.evidence / f"{backend}-{'runtime' if enabled else 'base'}.ppm"
            command = [str(args.exe.resolve()), "--backend", backend, "--capture", str(path.resolve())]
            if enabled:
                command.append("--joined-water" if args.joined_water else "--runtime-terrain")
            subprocess.run(command, check=True, timeout=160)
            paths.append(path)
        results[backend] = {"changedPixels": compare(*paths)}
    return results


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    source = parser.add_mutually_exclusive_group(required=True)
    source.add_argument("--url")
    source.add_argument("--exe", type=Path)
    parser.add_argument("--evidence", required=True, type=Path)
    parser.add_argument("--joined-water", action="store_true")
    args = parser.parse_args()
    args.evidence.mkdir(parents=True, exist_ok=True)
    report = browser(args) if args.url else windows(args)
    report_name = "joined-water-results.json" if args.joined_water else "terrain-runtime-results.json"
    (args.evidence / report_name).write_text(json.dumps(report, indent=2), encoding="utf-8")
    print(json.dumps(report, indent=2))


if __name__ == "__main__":
    main()
