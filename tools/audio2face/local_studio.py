#!/usr/bin/env python3
"""Host a local facial/MetaHuman studio and start its existing NVIDIA container on demand."""
import argparse
from functools import partial
from http.server import SimpleHTTPRequestHandler
import json
import logging
from logging.handlers import RotatingFileHandler
from pathlib import Path
import socket
import subprocess
import sys
import threading
import time

import a2f

ROOT = Path(__file__).resolve().parents[2]
SITE_PORT = 8129
BRIDGE_PORT = 8766
ENDPOINT = "127.0.0.1:52000"
CONTAINER = "webengine-audio2face-pipeline"
IMAGE = "nvcr.io/nim/nvidia/audio2face-3d:2.0"
LOG = logging.getLogger("facial-studio")


class LocalInference:
    def __init__(self, docker):
        self.docker = docker
        self.lock = threading.Lock()

    def docker_command(self, *args):
        return subprocess.run(
            [self.docker, *args], capture_output=True, text=True, timeout=10,
            creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
        )

    def ensure(self):
        try:
            import grpc
            import nvidia_ace.services.a2f_controller.v1_pb2_grpc
        except ImportError:
            raise RuntimeError("Install the WebEngine Audio2Face Python dependencies") from None

        def ready(timeout):
            # Start a fresh connection after Docker starts so the initial local
            # connection failure does not add gRPC reconnect backoff.
            with grpc.insecure_channel(ENDPOINT) as channel:
                future = grpc.channel_ready_future(channel)
                try:
                    future.result(timeout=timeout)
                    return True
                except grpc.FutureTimeoutError:
                    return False
                finally:
                    future.cancel()

        with self.lock:
            if ready(.25):
                return
            try:
                self.start_container()
                if not ready(30):
                    raise RuntimeError("Audio2Face did not become ready. See the local studio log")
                LOG.info("Audio2Face gRPC is ready")
            except (OSError, ValueError, subprocess.TimeoutExpired) as error:
                LOG.exception("Docker startup failed")
                raise RuntimeError("Docker startup failed. See the local studio log") from error
            except RuntimeError as error:
                LOG.error("%s", error)
                raise

    def start_container(self):
        local = ("--context", "desktop-linux")
        def docker_ready():
            try:
                return self.docker_command(*local, "info", "--format", "{{.ServerVersion}}").returncode == 0
            except subprocess.TimeoutExpired:
                return False

        if not docker_ready():
            LOG.info("Starting Docker Desktop")
            result = self.docker_command("desktop", "start", "--detach")
            if result.returncode:
                LOG.warning("Docker Desktop start returned %s: %s", result.returncode, result.stderr.strip())
            deadline = time.monotonic() + 90
            while not docker_ready():
                if time.monotonic() >= deadline:
                    raise RuntimeError("Docker Desktop did not become ready. See the local studio log")
                time.sleep(1)

        result = self.docker_command(*local, "container", "inspect", CONTAINER)
        if result.returncode:
            LOG.error("Container inspection failed: %s", result.stderr.strip())
            raise RuntimeError("Set up the WebEngine Audio2Face pipeline before running inference")
        container, = json.loads(result.stdout)
        ports = container["HostConfig"]["PortBindings"] or {}
        if (container["Config"]["Image"] != IMAGE or
                ports.get("52000/tcp") != [{"HostIp": "127.0.0.1", "HostPort": "52000"}]):
            raise RuntimeError("The Audio2Face container does not match the local studio setup")
        if not container["State"]["Running"]:
            LOG.info("Starting %s", CONTAINER)
            result = self.docker_command(*local, "start", CONTAINER)
            if result.returncode:
                LOG.error("Container start failed: %s", result.stderr.strip())
                raise RuntimeError("Could not start Audio2Face. See the local studio log")


class StudioFiles(SimpleHTTPRequestHandler):
    def __init__(self, *args, bridge_port=None, **kwargs):
        self.bridge_port = bridge_port
        super().__init__(*args, **kwargs)

    def log_message(self, *_):
        pass

    def parse_request(self):
        if not super().parse_request():
            return False
        if self.headers.get("Host") != f"127.0.0.1:{self.server.server_port}":
            self.send_error(403)
            return False
        return True

    def end_headers(self):
        self.send_header("X-WebEngine-Facial-Studio", "managed")
        if self.bridge_port is not None:
            self.send_header("X-WebEngine-Audio2Face-Bridge", f"http://127.0.0.1:{self.bridge_port}")
        super().end_headers()


def require_free_port(port):
    # Windows HTTPServer reuses addresses so a helper can restart while old
    # client sockets are in TIME_WAIT. Refuse to replace a live listener.
    try:
        connection = socket.create_connection(("127.0.0.1", port), timeout=.5)
    except (ConnectionRefusedError, TimeoutError):
        return
    with connection:
        raise RuntimeError(f"Port {port} already has a listener. Stop the previous studio server first.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--site", type=Path, default=ROOT / "build/web-release/facial-site")
    parser.add_argument("--docker", required=True, type=Path)
    parser.add_argument("--site-port", type=int, default=SITE_PORT)
    parser.add_argument("--bridge-port", type=int, default=BRIDGE_PORT)
    args = parser.parse_args()
    if not (1 <= args.site_port <= 65535 and 1 <= args.bridge_port <= 65535) or args.site_port == args.bridge_port:
        parser.error("Site and bridge ports must be distinct values in 1..65535")
    logs = ROOT / ("build/facial-studio-local" if args.site_port == SITE_PORT else f"build/facial-studio-local-{args.site_port}")
    logs.mkdir(parents=True, exist_ok=True)
    handler = RotatingFileHandler(logs / "studio.log", maxBytes=256 * 1024, backupCount=1, encoding="utf-8")
    logging.basicConfig(level=logging.INFO, format="%(asctime)s %(levelname)s %(message)s", handlers=[handler])
    # pythonw has no console. Capture tracebacks from request threads as well.
    sys.stderr = (logs / "requests.log").open("a", encoding="utf-8", buffering=1)
    try:
        if not (args.site / "index.html").is_file():
            raise RuntimeError(f"Build the browser studio first: {args.site}")
        fixture = ROOT / "assets/facial-demo"
        replay = (a2f.validate_clip(a2f.strict_json(a2f.read_bounded(fixture / "welcome.face.json"))),
                  a2f.read_bounded(fixture / "welcome.wav"))
        require_free_port(args.site_port)
        require_free_port(args.bridge_port)
        with a2f.BridgeServer(
            ("127.0.0.1", args.bridge_port), endpoint=ENDPOINT, replay=replay,
            origin=f"http://127.0.0.1:{args.site_port}", ensure_inference=LocalInference(args.docker).ensure,
        ) as bridge, a2f.LocalHTTPServer(
            ("127.0.0.1", args.site_port), partial(StudioFiles, directory=args.site, bridge_port=args.bridge_port),
        ) as site:
            # If either listener cannot bind, close both and report the conflict.
            worker = threading.Thread(target=bridge.serve_forever, daemon=True)
            worker.start()
            LOG.info("Studio ready on %s, bridge on %s", args.site_port, args.bridge_port)
            try:
                site.serve_forever()
            finally:
                bridge.shutdown()
                worker.join()
    except KeyboardInterrupt:
        pass
    except Exception:
        LOG.exception("Local studio failed to start")
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
