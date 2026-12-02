"""Capture and audit the same WebEngine scene on browser and Windows renderers."""

import argparse
import functools
import hashlib
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import math
import os
from pathlib import Path
import shutil
import statistics
import subprocess
import sys
import tempfile
import threading
from urllib.parse import urlsplit

from PIL import Image, ImageChops, ImageStat


WINDOWS_RENDERERS = ("d3d12", "dawn")
BROWSER_RENDERERS = ("webgpu", "webgl2")
MEMORY_COUNTERS = ("cpuAssetBytes", "frameStorageBytes", "gpuPayloadBytes", "gpuTextureBytes",
                   "textureMipResidentBytes", "textureMipFullBytes")
DEFERRED_COUNTERS = ("deferredAssetUploads", "deferredAssetDraws")
UPLOAD_COUNTERS = DEFERRED_COUNTERS + ("assetUploadBytes", "assetUploadResources", "textureUploadBytes")
MIME_TYPES = {"html": "text/html", "js": "text/javascript", "wasm": "application/wasm"}


class Handler(BaseHTTPRequestHandler):
    def __init__(self, *args, site, scene, **kwargs):
        self.site, self.scene = site, scene
        super().__init__(*args, **kwargs)

    def do_GET(self):
        path = urlsplit(self.path).path.lstrip("/") or "index.html"
        file = self.scene if path == "scene.wescene" else (self.site / path).resolve()
        if path != "scene.wescene" and not file.is_relative_to(self.site):
            self.send_error(404)
            return
        if not file.is_file():
            self.send_error(404)
            return
        with file.open("rb") as stream:
            self.send_response(200)
            self.send_header("Content-Type", MIME_TYPES.get(file.suffix[1:], "application/octet-stream"))
            self.send_header("Content-Length", str(file.stat().st_size))
            self.end_headers()
            shutil.copyfileobj(stream, self.wfile)

    def log_message(self, *args):
        pass


def run_browser(args, scene, backends, result):
    from playwright.sync_api import sync_playwright

    site = args.site.resolve()
    for filename in ("index.html", "validation.js", "scene_validation.js", "scene_validation.wasm"):
        if not (site / filename).is_file():
            raise FileNotFoundError(f"Missing browser build output {site / filename}")
    handler = functools.partial(Handler, site=site, scene=scene)
    with ThreadingHTTPServer(("127.0.0.1", 0), handler) as server, sync_playwright() as play:
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        try:
            with play.chromium.launch(executable_path=args.browser, headless=True, args=args.browser_arg) as browser:
                for backend in backends:
                    try:
                        raw = capture_browser(browser, server.server_port, args, backend)
                        result["backends"][backend] = summarize_backend(args, backend, raw)
                    except Exception as error:
                        result["errors"][backend] = str(error)
        finally:
            server.shutdown()
            thread.join()


def capture_browser(browser, port, args, backend):
    evidence = args.evidence / backend
    evidence.mkdir(exist_ok=True)
    page = browser.new_page(viewport={"width": args.width, "height": args.height}, device_scale_factor=1)
    errors = []
    page.on("pageerror", lambda error: errors.append(str(error)))
    try:
        page.goto(f"http://127.0.0.1:{port}/?renderer={backend}", timeout=args.timeout * 1000)
        page.wait_for_function("validation.audit || validation.error || window.validationError", timeout=args.timeout * 1000)
        failure = page.evaluate("validation.error || window.validationError")
        if failure:
            raise RuntimeError(failure)
        audit = page.evaluate("validation.audit")
        views = []
        for index in range(len(audit["viewIds"])):
            view = page.evaluate("([index,samples]) => measureValidationView(index,samples)", [index, args.samples])
            view["capture"] = f"view-{index}.png"
            page.locator("#viewport").screenshot(path=evidence / view["capture"])
            views.append(view)
        if errors:
            raise RuntimeError("; ".join(errors))
        return {"audit": audit, "archiveLoadMs": page.evaluate("validation.archiveLoadMs"), "views": views}
    finally:
        page.close()


def capture_windows(args, scene, backend):
    evidence = args.evidence / backend
    evidence.mkdir(exist_ok=True)
    raw_file = evidence / "native.json"
    command = [str(args.exe.resolve()), backend, str(scene), str(evidence), str(raw_file),
               str(args.samples), str(args.width), str(args.height)]
    process = subprocess.run(command, capture_output=True, text=True, errors="replace", timeout=args.timeout)
    if process.returncode:
        raise RuntimeError(process.stderr.strip() or process.stdout.strip() or f"Exit code {process.returncode}")
    raw = json.loads(raw_file.read_text(encoding="utf-8"))
    for view in raw["views"]:
        source = evidence / view["capture"]
        target = source.with_suffix(".png")
        with Image.open(source) as image:
            image.convert("RGB").save(target)
        view["capture"] = target.name
    return raw


def summary(samples):
    values = sorted(samples)
    if not values or any(not math.isfinite(x) or x < 0 for x in values):
        raise ValueError("Invalid or missing frame timings")
    return {"mean": statistics.fmean(values), "p95": values[math.ceil(len(values) * .95) - 1],
            "p99": values[math.ceil(len(values) * .99) - 1], "max": values[-1]}


def summarize_capture(args, backend, capture):
    with Image.open(args.evidence / backend / capture) as source:
        image = source.convert("RGB")
    if image.size != (args.width, args.height):
        raise ValueError(f"Unexpected capture size {image.size}")
    result = {"file": f"{backend}/{capture}", "width": image.width, "height": image.height,
              "channelStdDev": ImageStat.Stat(image).stddev}
    if args.baseline:
        with Image.open(args.baseline / backend / capture) as source:
            baseline = source.convert("RGB")
        if image.size != baseline.size:
            raise ValueError(f"Capture and baseline dimensions differ for {backend}/{capture}")
        difference = ImageChops.difference(image, baseline)
        result["baselineMeanAbsoluteDifference"] = statistics.fmean(ImageStat.Stat(difference).mean)
    return result


def summarize_backend(args, backend, raw):
    issues = []
    audit = raw["audit"]
    missing = sorted(set(args.require_collider) - set(audit["actorsWithSolidCollision"]))
    issues.extend(f"Actor {actor} has no active solid collision" for actor in missing)
    issues.extend(f"Missing camera follow target {target}" for target in audit["missingCameraFollowTargets"])
    views = []
    if [view["cameraId"] for view in raw["views"]] != audit["viewIds"]:
        raise ValueError("Captured camera IDs do not match the archive audit")
    for view in raw["views"]:
        if len(view["stepMs"]) != args.samples or len(view["intervalMs"]) != args.samples:
            raise ValueError(f"Missing frame samples for {view['cameraId']}")
        observed = []
        for report in view["performance"]:
            if report.get("windowSamples", 0):
                observed.append((report, report["current"]))
            elif backend == "d3d12" and report.get("counters"):
                observed.append((report, report["counters"]))
        if not observed:
            raise ValueError(f"Renderer did not report performance for {view['cameraId']}")
        latest, latest_counters = observed[-1]
        currents = [counters for _, counters in observed]
        capture = summarize_capture(args, backend, view["capture"])
        interval = summary(view["intervalMs"])
        if (args.max_frame_p95_ms is not None and interval["p95"] > args.max_frame_p95_ms):
            issues.append(f"{view['cameraId']} frame interval p95 exceeds {args.max_frame_p95_ms:g} ms")
        if any(latest_counters.get(key, 0) for key in DEFERRED_COUNTERS):
            issues.append(f"{view['cameraId']} had deferred asset uploads or draws in the final renderer report")
        if args.baseline and capture["baselineMeanAbsoluteDifference"] > args.max_image_mae:
            issues.append(f"{view['cameraId']} differs from the baseline by more than {args.max_image_mae:g} RGB levels")
        keys = MEMORY_COUNTERS + UPLOAD_COUNTERS
        peaks = {key: max(frame[key] for frame in currents if key in frame) for key in keys if any(key in frame for frame in currents)}
        views.append({"cameraId": view["cameraId"], "capture": capture,
                      "samples": {"intervalMs": view["intervalMs"], "stepMs": view["stepMs"]},
                      "frameIntervalMs": interval, "hostStepMs": summary(view["stepMs"]),
                      "observedCounterPeaks": peaks, "rendererReports": len(observed),
                      "lastCounters": latest_counters, "lastRendererReport": latest})
    return {"archiveLoadMs": raw["archiveLoadMs"], "audit": audit, "views": views, "issues": issues}


def sha256(path):
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(functools.partial(stream.read, 1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--scene", type=Path, required=True)
    parser.add_argument("--evidence", type=Path, required=True)
    parser.add_argument("--exe", type=Path, help="Path to the Windows scene_validation.exe")
    parser.add_argument("--site", type=Path, help="Directory containing the browser scene_validation build")
    parser.add_argument("--renderer", choices=WINDOWS_RENDERERS + BROWSER_RENDERERS, action="append")
    parser.add_argument("--browser", default=os.environ.get("BROWSER_EXECUTABLE"), help="Chromium executable override")
    parser.add_argument("--browser-arg", action="append", default=[], help="Chromium launch option, e.g. --browser-arg=--enable-unsafe-webgpu")
    parser.add_argument("--samples", type=int, default=32)
    parser.add_argument("--width", type=int, default=640)
    parser.add_argument("--height", type=int, default=360)
    parser.add_argument("--timeout", type=int, default=120, help="Windows process and browser load timeout in seconds")
    parser.add_argument("--require-collider", default=[], action="append", metavar="SAVED_ACTOR_ID")
    parser.add_argument("--max-frame-p95-ms", type=float)
    parser.add_argument("--baseline", type=Path, help="Previous evidence directory for per-renderer pixel comparison")
    parser.add_argument("--max-image-mae", type=float, default=0, help="Allowed mean absolute RGB level difference, from 0 to 255")
    args = parser.parse_args()
    available = (WINDOWS_RENDERERS if args.exe else ()) + (BROWSER_RENDERERS if args.site else ())
    backends = tuple(dict.fromkeys(args.renderer or available))
    if not backends or any(backend not in available for backend in backends):
        parser.error("Specify --exe for Windows renderers and/or --site for browser renderers")
    if (not 4 <= args.samples <= 120 or not 64 <= args.width <= 1920 or
            not 64 <= args.height <= 1080 or args.timeout < 1):
        parser.error("Invalid dimensions, timeout or sample count")
    if not 0 <= args.max_image_mae <= 255 or (args.max_frame_p95_ms is not None and
            (not math.isfinite(args.max_frame_p95_ms) or args.max_frame_p95_ms <= 0)):
        parser.error("Invalid capture comparison threshold")
    if args.baseline and args.baseline.resolve() == args.evidence.resolve():
        parser.error("Baseline and evidence must be separate directories")
    args.evidence = args.evidence.resolve()
    args.evidence.mkdir(parents=True, exist_ok=True)
    result = {"version": 1, "scene": str(args.scene.resolve()), "sampleCountPerView": args.samples,
              "width": args.width, "height": args.height, "backends": {}, "errors": {}}
    with tempfile.TemporaryDirectory(prefix="scene-validation-") as temporary:
        scene = Path(temporary, "scene.wescene")
        try:
            if not 1 <= args.scene.stat().st_size <= 512 * 1024 * 1024:
                raise ValueError("Scene archive is empty or exceeds the 512 MiB archive limit")
            shutil.copyfile(args.scene, scene)
            result["sceneSha256"] = sha256(scene)
        except (OSError, ValueError) as error:
            result["errors"]["scene"] = str(error)
        if "scene" not in result["errors"]:
            for backend in (name for name in backends if name in WINDOWS_RENDERERS):
                try:
                    result["backends"][backend] = summarize_backend(args, backend, capture_windows(args, scene, backend))
                except (OSError, ValueError, RuntimeError, subprocess.TimeoutExpired) as error:
                    result["errors"][backend] = str(error)
            browser_backends = [name for name in backends if name in BROWSER_RENDERERS]
            if browser_backends:
                try:
                    run_browser(args, scene, browser_backends, result)
                except Exception as error:
                    result["errors"]["browser"] = str(error)
    if result["backends"]:
        audits = [entry["audit"] for entry in result["backends"].values()]
        if any(audit != audits[0] for audit in audits[1:]):
            result["errors"]["audit"] = "Renderer hosts disagreed on the same archive audit"
    report = args.evidence / "scene-validation.json"
    report.write_text(json.dumps(result, indent=2, allow_nan=False) + "\n", encoding="utf-8")
    for backend, entry in result["backends"].items():
        print(f"{backend}: {len(entry['views'])} captures, {len(entry['issues'])} issues")
        for issue in entry["issues"]:
            print(f"  {issue}", file=sys.stderr)
    for scope, error in result["errors"].items():
        print(f"{scope}: {error}", file=sys.stderr)
    print(report)
    return 1 if result["errors"] or any(backend["issues"] for backend in result["backends"].values()) else 0


if __name__ == "__main__":
    sys.exit(main())
