"""Verify runtime mesh edits, post volumes and viewport-scoped exposure on every renderer."""
import argparse
from functools import partial
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
import os
import subprocess
import threading

from PIL import Image


PAGE = b"""<!doctype html><meta charset="utf-8">
<style>*{margin:0}canvas{display:block;width:256px;height:256px}</style>
<canvas id="viewport" width="256" height="256"></canvas><script>
window.engineStatus=(message,error)=>{if(error) window.meshError=message};
window.engineStats=()=>{}; window.enginePerformance=()=>{};
var Module={canvas:document.querySelector("canvas"),onAbort:e=>window.meshError=String(e)};
</script><script src="/runtime_mesh_render_tests.js"></script>"""


class FixtureHandler(SimpleHTTPRequestHandler):
    def do_GET(self):
        if self.path.partition("?")[0] != "/":
            return super().do_GET()
        self.send_response(200)
        self.send_header("Content-Type", "text/html")
        self.send_header("Content-Length", str(len(PAGE)))
        self.end_headers()
        self.wfile.write(PAGE)

    def log_message(self, *args):
        pass


def verify(path, stage):
    with Image.open(path) as capture:
        image = capture.convert("RGB")
        if stage >= 5:
            middle_x = image.width // 2
            y = image.height // 10
            dark = image.getpixel((image.width // 4, y))
            bright = image.getpixel((3 * image.width // 4, y))
            if stage == 5:
                assert max(dark) < 55 and min(bright) > 160, (path, dark, bright)
            else:
                assert 65 < min(dark) <= max(dark) < 95, (path, dark)
                assert 105 < min(bright) <= max(bright) < 145, (path, bright)
                for x, reference in ((middle_x - 2, dark), (middle_x + 2, bright)):
                    edge = image.getpixel((x, y))
                    assert max(abs(a - b) for a, b in zip(edge, reference)) <= 2, (path, edge, reference)
            return
        if stage >= 3:
            left = image.getpixel((image.width//4, image.height//10))
            right = image.getpixel((3*image.width//4, image.height//10))
            if stage == 3:
                assert min(left) > max(right)+25, (path, left, right)
            else:
                assert max(abs(a-b) for a,b in zip(left,right)) <= 2, (path, left, right)
            return
        for y, colors in [(0.325, [0 if stage == 0 else None, 0 if stage else None, 0 if stage < 2 else None]),
                          (0.675, [1, None, 1])]:
            for x, expected in zip((0.225, 0.5, 0.775), colors):
                pixel = image.getpixel((round(x * image.width), round(y * image.height)))
                if expected is None:
                    assert max(pixel) < 70, (path, x, y, pixel)
                else:
                    assert pixel[expected] > 170 and all(p < 70 for i, p in enumerate(pixel) if i != expected), (path, x, y, pixel)


def browser(site, evidence):
    from playwright.sync_api import sync_playwright

    handler = partial(FixtureHandler, directory=site.resolve())
    with ThreadingHTTPServer(("127.0.0.1", 0), handler) as server, sync_playwright() as playwright:
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        chrome = playwright.chromium.launch(executable_path=os.environ.get("BROWSER_EXECUTABLE"))
        try:
            for renderer in ("webgpu", "webgl2"):
                page = chrome.new_page(viewport={"width": 256, "height": 256}, device_scale_factor=1)
                page.goto(f"http://127.0.0.1:{server.server_port}/?renderer={renderer}&gpuTiming=off")
                for stage in range(7):
                    page.evaluate("(stage) => window.meshRequestedStage=stage", stage)
                    page.wait_for_function("(stage) => window.meshError || window.meshRenderedStage===stage", arg=stage)
                    error = page.evaluate("window.meshError")
                    if error:
                        raise RuntimeError(error)
                    path = evidence / f"{renderer}-{stage}.png"
                    page.locator("canvas").screenshot(path=path)
                    verify(path, stage)
                print(f"{renderer}: runtime mesh edits, post volumes and viewport-scoped exposure passed")
                page.close()
        finally:
            chrome.close()
            server.shutdown()
            thread.join()


def windows(executable, evidence):
    for renderer in ("dawn", "d3d12"):
        subprocess.run([executable.resolve(), renderer, evidence.resolve()], timeout=60, check=True)
        for stage in range(7):
            verify(evidence / f"{renderer}-{stage}.ppm", stage)
        print(f"{renderer}: runtime mesh edits, post volumes and viewport-scoped exposure passed")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    backend = parser.add_mutually_exclusive_group(required=True)
    backend.add_argument("--site", type=Path)
    backend.add_argument("--exe", type=Path)
    parser.add_argument("--evidence", type=Path, required=True)
    args = parser.parse_args()
    args.evidence.mkdir(parents=True, exist_ok=True)
    if args.site:
        browser(args.site, args.evidence)
    else:
        windows(args.exe, args.evidence)
