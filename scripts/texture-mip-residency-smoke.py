"""Render a colored mip chain through WebGPU, WebGL2, Windows Dawn or direct D3D12."""

import argparse
from functools import partial
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
import io
import json
import os
from pathlib import Path
import subprocess
import threading

from PIL import Image


PAGE = b"""<!doctype html><meta charset="utf-8">
<style>*{margin:0}canvas{display:block;width:384px;height:384px}</style>
<canvas id="viewport" width="384" height="384"></canvas><script>
window.mipSamples=[];
window.engineStatus=(message,error)=>{if(error) window.mipError=message};
window.engineStats=()=>{};
window.EngineQuality={report:r=>{window.renderState=r}};
window.enginePerformance=s=>{if(s.windowSamples) mipSamples.push(s.current)};
var Module={canvas:document.querySelector("canvas"),onAbort:e=>window.mipError=String(e)};
</script><script src="/texture_mip_render_tests.js"></script>"""

COARSE_BYTES = 21844
FULL_BYTES = 349524
MIP_FIELDS = (
    "partialMipTextures",
    "textureMipResidentBytes",
    "textureMipFullBytes",
    "textureMipPromotions",
    "textureMipPromotionBytes",
)


class Handler(SimpleHTTPRequestHandler):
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


def check_color(image, wanted):
    rgb = image.convert("RGB")
    center = rgb.getpixel((rgb.width // 2, rgb.height // 2))
    assert center[wanted] > 140 and max(value for i, value in enumerate(center) if i != wanted) < 50, center
    return center


def check_samples(samples, *, require_promotions):
    entries = [sample for sample in samples if sample.get("textureMipFullBytes") == FULL_BYTES]
    amounts = [sample["textureMipResidentBytes"] for sample in entries]
    assert COARSE_BYTES in amounts and FULL_BYTES in amounts and amounts[-1] == COARSE_BYTES, amounts
    assert all(sample["textureMipPromotions"] <= 1 for sample in entries)
    assert all(sample["partialMipTextures"] == (sample["textureMipResidentBytes"] < FULL_BYTES) for sample in entries)
    if require_promotions:
        assert [sample["textureMipPromotionBytes"] for sample in entries if sample["textureMipPromotions"]] == [65536, 262144]
    return [dict(zip(MIP_FIELDS, values)) for values in dict.fromkeys(tuple(sample[key] for key in MIP_FIELDS) for sample in entries)]


def browser_smoke(args):
    from playwright.sync_api import sync_playwright

    handler = partial(Handler, directory=str(args.site.resolve()))
    with ThreadingHTTPServer(("127.0.0.1", 0), handler) as server, sync_playwright() as play:
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        browser = play.chromium.launch(executable_path=os.environ.get("BROWSER_EXECUTABLE"), headless=True)
        result = {}
        try:
            for backend in ("webgpu", "webgl2"):
                page = browser.new_page(viewport={"width": 384, "height": 384})
                errors = []
                page.on("pageerror", lambda error: errors.append(str(error)))
                budget = "&budget=1" if args.budget else ""
                page.goto(f"http://127.0.0.1:{server.server_port}/?renderer={backend}&gpuTiming=off{budget}")

                def wait(expression):
                    page.wait_for_function(f"window.mipError || ({expression})", timeout=45000)
                    if error := page.evaluate("window.mipError"):
                        raise RuntimeError(error)

                def capture(label, color):
                    image = page.locator("#viewport").screenshot(path=args.evidence / f"{backend}-{label}.png")
                    return check_color(Image.open(io.BytesIO(image)), color)

                low_ready = ("mipSamples.at(-1)?.managedMaterialTextureBytes >= 21844 && "
                             "mipSamples.at(-1)?.managedMaterialTextureBytes < 87380" if args.budget
                             else f"mipSamples.at(-1)?.textureMipResidentBytes === {COARSE_BYTES}")
                wait(f"window.preparationStage === 5 && {low_ready}")
                state = page.evaluate("window.renderState")
                assert state["backend"] == backend and state["textureMipResidency"], state
                coarse = capture("coarse", 0)
                page.evaluate("window.mipNear=true")
                fine_ready = ("mipSamples.at(-1)?.managedMaterialTextureBytes >= 87380" if args.budget
                              else f"mipSamples.at(-1)?.textureMipResidentBytes === {FULL_BYTES}")
                wait(fine_ready)
                fine = capture("fine", 2 if args.budget else 1)
                page.evaluate("window.mipNear=false; window.mipLoss=true")
                wait(f"renderState?.generation > {state['generation']} && {low_ready}")
                recovered = capture("recovered", 0)
                samples = page.evaluate("mipSamples")
                samples = check_budget(samples) if args.budget else check_samples(samples, require_promotions=True)
                assert not errors, errors
                result[backend] = {"coarse": coarse, "fine": fine, "recovered": recovered, "samples": samples}
                page.close()
        finally:
            browser.close()
            server.shutdown()
            thread.join()
        return result


def check_budget(samples):
    amounts = sorted(set(sample["managedMaterialTextureBytes"] for sample in samples
                         if sample.get("materialTextureBudgetBytes") == 90000))
    assert any(COARSE_BYTES <= value < 87380 for value in amounts), amounts
    assert any(87380 <= value <= 90000 for value in amounts), amounts
    assert all(value <= 90000 for value in amounts), amounts
    return amounts


def windows_smoke(args):
    result = {}
    for backend in ("d3d12", "dawn"):
        run = subprocess.run(
            [str(args.exe.resolve()), backend, str(args.evidence.resolve())] + (["--budget"] if args.budget else []),
            capture_output=True, text=True, timeout=60, env={**os.environ, "WEBENGINE_GPU_TIMING": "0"},
        )
        assert run.returncode == 0, run.stderr
        assert "prepared candidate and presented its first frame" in run.stdout, run.stdout
        reports = [json.loads(line) for line in run.stdout.splitlines() if line.startswith("{")]
        stats = [report.get("counters", report.get("current", {})) for report in reports]
        samples = check_budget(stats) if args.budget else check_samples(stats, require_promotions=False)
        result[backend] = {"samples": samples}
        for label, color in (("coarse", 0), ("fine", 2 if args.budget else 1), ("recovered", 0)):
            with Image.open(args.evidence / f"{backend}-{label}.ppm") as image:
                result[backend][label] = check_color(image, color)
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    host = parser.add_mutually_exclusive_group(required=True)
    host.add_argument("--exe", type=Path)
    host.add_argument("--site", type=Path)
    parser.add_argument("--evidence", type=Path, required=True)
    parser.add_argument("--budget", action="store_true")
    args = parser.parse_args()
    args.evidence.mkdir(parents=True, exist_ok=True)
    result = browser_smoke(args) if args.site else windows_smoke(args)
    name = "browser" if args.site else "windows"
    (args.evidence / f"{name}.json").write_text(json.dumps(result, indent=2), encoding="utf-8")
    print(json.dumps(result))


if __name__ == "__main__":
    main()
