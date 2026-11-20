"""Check cooked GPU pixels on a selected host. Requires Pillow and browser Playwright for --site."""
import argparse
from functools import partial
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import io
import json
import os
from pathlib import Path
import subprocess
import threading

from PIL import Image


def check_pixels(image):
    counts = dict.fromkeys(("red", "green", "blue", "yellow"), 0)
    for frequency, (red, green, blue) in image.convert("RGB").getcolors(image.width * image.height):
        if red > 110 and red > max(green, blue) * 1.5:
            counts["red"] += frequency
        if green > 110 and green > max(red, blue) * 1.5:
            counts["green"] += frequency
        if blue > 110 and blue > max(red, green) * 1.5:
            counts["blue"] += frequency
        if min(red, green) > 110 and min(red, green) > blue * 1.5:
            counts["yellow"] += frequency
    if min(counts.values()) < image.width * image.height * 0.003:
        raise AssertionError(f"Expected four colors from the cooked UV texture: {counts}")
    return counts


PAGE = b"""<!doctype html><meta charset="utf-8"><style>*{margin:0}canvas{display:block;width:320px;height:320px}</style>
<canvas id="viewport" width="320" height="320"></canvas><script>
window.samples=[];
window.engineStatus=(message,error)=>{if(error)window.cookedError=message};
window.engineStats=()=>{};
window.EngineQuality={report:r=>{window.backend=r.backend;window.materialAnisotropy=r.materialAnisotropy}};
window.enginePerformance=s=>{if(s.windowSamples) samples.push(s.current)};
var Module={canvas:document.querySelector('canvas'),onAbort:e=>window.cookedError=String(e)};
</script><script src="/cooked_render_tests.js"></script>"""


class Handler(BaseHTTPRequestHandler):
    def __init__(self, *args, site, package, **kwargs):
        self.site, self.package = site, package
        super().__init__(*args, **kwargs)

    def do_GET(self):
        path = self.path.partition("?")[0].lstrip("/")
        if not path:
            data, mime = PAGE, "text/html"
        else:
            base = self.site
            if path.startswith("cooked/"):
                path = path.removeprefix("cooked/")
                base = self.package
            file = (base / path).resolve()
            if not file.is_relative_to(base) or not file.is_file():
                self.send_error(404)
                return
            data = file.read_bytes()
            mime = {"js": "text/javascript", "wasm": "application/wasm"}.get(file.suffix[1:], "application/octet-stream")
        self.send_response(200)
        self.send_header("Content-Type", mime)
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def log_message(self, *args):
        pass


def browser_smoke(args):
    from playwright.sync_api import sync_playwright

    handler = partial(Handler, site=args.site.resolve(), package=args.package.resolve())
    with ThreadingHTTPServer(("127.0.0.1", 0), handler) as server, sync_playwright() as play:
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        browser = play.chromium.launch(executable_path=os.environ.get("BROWSER_EXECUTABLE"), headless=True)
        result = {}
        try:
            for backend in ("webgpu", "webgl2"):
                page = browser.new_page(viewport={"width": 320, "height": 320})
                errors = []
                page.on("pageerror", lambda error: errors.append(str(error)))
                page.goto(f"http://127.0.0.1:{server.server_port}/?renderer={backend}&gpuTiming=off")
                page.wait_for_function("window.cookedError || samples.some(x=>x.drawCalls>0 && !x.deferredAssetDraws) && samples.length>16", timeout=60000)
                if error := page.evaluate("window.cookedError"):
                    raise RuntimeError(error)
                assert not errors, errors
                assert page.evaluate("window.backend") == backend
                samples = page.evaluate("window.samples")
                assert max(s["assetUploadResources"] for s in samples) == 1
                assert any(s["deferredAssetDraws"] > 0 for s in samples)
                assert any(s["deferredAssetUploads"] > 0 for s in samples)
                assert samples[-1]["drawCalls"] > 0 and samples[-1]["deferredAssetDraws"] == 0
                anisotropy = page.evaluate("window.materialAnisotropy")
                if backend == "webgl2" and anisotropy and anisotropy > 1:
                    # One 2x2 RGBA base (16 bytes) and its 1x1 authored mip (4 bytes).
                    assert any(s["assetUploadBytes"] == 20 for s in samples)
                capture = page.locator("#viewport").screenshot(path=args.evidence / (backend + ".png"))
                result[backend] = {"pixels": check_pixels(Image.open(io.BytesIO(capture))),
                                   "materialAnisotropy": anisotropy,
                                   "coldFrames": [{k: s[k] for k in ("drawCalls", "assetUploadResources", "assetUploadBytes", "deferredAssetDraws", "deferredAssetUploads")}
                                                  for s in samples[:16]]}
                page.close()
        finally:
            browser.close()
            server.shutdown()
            thread.join()
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    host = parser.add_mutually_exclusive_group(required=True)
    host.add_argument("--exe", type=Path)
    host.add_argument("--site", type=Path)
    parser.add_argument("--package", type=Path, required=True)
    parser.add_argument("--evidence", type=Path, required=True)
    args = parser.parse_args()
    args.evidence.mkdir(parents=True, exist_ok=True)
    if args.site:
        result = browser_smoke(args)
        name = "browser"
    else:
        result = {}
        for backend in ("d3d12", "dawn"):
            capture = args.evidence / (backend + ".ppm")
            subprocess.run([str(args.exe.resolve()), backend, str(args.package.resolve()), str(capture.resolve())],
                           check=True, timeout=60)
            with Image.open(capture) as image:
                result[backend] = {"pixels": check_pixels(image)}
        name = "windows"
    (args.evidence / (name + ".json")).write_text(json.dumps(result, indent=2), encoding="utf-8")
    print(json.dumps(result))


if __name__ == "__main__":
    main()
