"""Play Signal Run on Platform2D browser and Windows hosts and compare captures."""

import argparse
import functools
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
import json
import os
from pathlib import Path
import subprocess
import threading

from PIL import Image, ImageChops


class QuietHandler(SimpleHTTPRequestHandler):
    def log_message(self, *_):
        pass


def verify_state(state):
    if not (state["jumps"] == 1 and state["lands"] >= 2 and state["respawns"] == 1
            and state["grounded"] and state["pickedUp"] and state["complete"]
            and 6.9 <= state["x"] < 8.5 and abs(state["z"]) < 0.001):
        raise RuntimeError(f"Unexpected completion state: {state}")


def verify_pixels(start, complete):
    with Image.open(start) as first, Image.open(complete) as second:
        before, after = first.convert("RGB"), second.convert("RGB")
    if before.size != after.size:
        raise RuntimeError(f"Capture dimensions changed: {before.size}, {after.size}")
    red, green, blue = ImageChops.difference(before, after).split()
    maximum = ImageChops.lighter(ImageChops.lighter(red, green), blue)
    changed = sum(maximum.histogram()[25:])
    if changed < 120 or len(before.getcolors(65536) or ()) < 12:
        raise RuntimeError(f"Expected a visible level and changing sprite/beacon pixels, got {changed}")
    return {"size": list(before.size), "changedPixels": changed}


def run_windows(exe, backend, evidence):
    evidence.mkdir(parents=True, exist_ok=True)
    command = [str(exe), "--backend", backend, "--smoke", str(evidence)]
    subprocess.run(command, check=True, timeout=70)
    state = json.loads((evidence / "state.json").read_text(encoding="utf-8"))
    verify_state(state)
    return verify_pixels(evidence / "start.ppm", evidence / "complete.ppm") | {"state": state}


def play_browser(browser, port, backend, evidence):
    from playwright.sync_api import TimeoutError as PlaywrightTimeoutError

    evidence.mkdir(parents=True, exist_ok=True)
    page = browser.new_page(viewport={"width": 1040, "height": 830}, device_scale_factor=1)
    errors = []
    page.on("pageerror", lambda error: errors.append(str(error)))
    page.on("console", lambda message: errors.append(message.text) if message.type == "error" else None)
    try:
        page.goto(f"http://127.0.0.1:{port}/?backend={backend}")

        def wait_until(expression, timeout=10000):
            try:
                page.wait_for_function(f"({expression}) || window.platform2dError", timeout=timeout)
            except PlaywrightTimeoutError as error:
                state = page.evaluate("window.platform2dState")
                reported = "; ".join(errors) or "No console errors"
                raise RuntimeError(f"{backend} timed out waiting for {expression}. State: {state}. {reported}") from error
            failure = page.evaluate("window.platform2dError")
            if failure:
                raise RuntimeError(f"{backend} runtime failure: {failure}")

        wait_until("window.platform2dState?.frames > 3", timeout=25000)
        wait_until("window.platform2dState?.grounded")
        if page.evaluate("window.platform2dState.backend") != backend:
            raise RuntimeError(f"Expected the forced browser backend {backend}")
        canvas = page.locator("#viewport")
        canvas.screenshot(path=evidence / "start.png")
        page.keyboard.down("ArrowRight")
        wait_until("window.platform2dState.respawns > 0")
        page.keyboard.up("ArrowRight")
        wait_until("window.platform2dState.grounded")
        page.keyboard.down("ArrowRight")
        wait_until("window.platform2dState.x >= .28")
        page.keyboard.down("Space")
        wait_until("window.platform2dState.complete")
        page.keyboard.up("ArrowRight")
        page.keyboard.up("Space")
        canvas.screenshot(path=evidence / "complete.png")
        state = page.evaluate("window.platform2dState")
        verify_state(state)
        if errors:
            raise RuntimeError("; ".join(errors))
        return verify_pixels(evidence / "start.png", evidence / "complete.png") | {"state": state}
    finally:
        page.close()


def run_browser(site, executable, arguments, evidence):
    from playwright.sync_api import sync_playwright

    handler = functools.partial(QuietHandler, directory=site)
    with ThreadingHTTPServer(("127.0.0.1", 0), handler) as server, sync_playwright() as playwright:
        thread = threading.Thread(target=server.serve_forever)
        thread.start()
        try:
            with playwright.chromium.launch(executable_path=executable, args=arguments) as browser:
                return {
                    backend: play_browser(browser, server.server_port, backend, evidence / backend)
                    for backend in ("webgpu", "webgl2")
                }
        finally:
            server.shutdown()
            thread.join()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--site", type=Path, help="Browser build's platform2d-site directory")
    parser.add_argument("--exe", type=Path, help="Windows platform2d_demo_windows executable")
    parser.add_argument("--evidence", type=Path, required=True)
    parser.add_argument("--browser", default=os.environ.get("BROWSER_EXECUTABLE"))
    parser.add_argument("--browser-arg", action="append", default=[])
    args = parser.parse_args()
    if not (args.site or args.exe):
        parser.error("Pass --site and/or --exe")
    evidence = args.evidence.resolve()
    evidence.mkdir(parents=True, exist_ok=True)
    report = {}
    if args.site:
        report.update(run_browser(args.site.resolve(strict=True), args.browser, args.browser_arg, evidence))
    if args.exe:
        executable = args.exe.resolve(strict=True)
        for backend in ("dawn", "d3d12"):
            report[backend] = run_windows(executable, backend, evidence / backend)
    output = evidence / "platform2d.json"
    output.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print(output)


if __name__ == "__main__":
    main()
