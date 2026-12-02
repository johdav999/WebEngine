"""Exercise the TRELLIS subprocess, GLB gate, and job-store boundaries."""

from __future__ import annotations

import argparse
import base64
import json
import shutil
import struct
import subprocess
import sys
import tempfile
import time
import unittest
from pathlib import Path
from unittest.mock import patch

import trellis


PNG = base64.b64decode(
    "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVQIHWP4z8DwHwAFgAI/ScLttAAAAABJRU5ErkJggg=="
)
THIS = Path(__file__).resolve()


def write_fixture(path: Path, mode: str) -> None:
    triangle = struct.pack("<9f6f3I", 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 1,
                           0, 1, (3 if mode == "invalid-index" else 2))
    data = triangle + PNG
    data += b"\0" * (-len(data) % 4)
    if mode == "large":
        data += bytes(32 * 1024 * 1024)
    doc = {
        "asset": {"version": "2.0", "generator": "test fixture"},
        "scene": 0,
        "scenes": [{"nodes": [0]}],
        "nodes": [{"mesh": 0}],
        "meshes": [{"primitives": [{"attributes": {"POSITION": 0, "TEXCOORD_0": 1},
                                     "indices": 2, "material": 0}]}],
        "materials": [{"pbrMetallicRoughness": {"baseColorTexture": {"index": 0},
                                                "metallicRoughnessTexture": {"index": 0}}}],
        "textures": [{"source": 0}],
        "images": [{"bufferView": 3, "mimeType": "image/png"}],
        "accessors": [
            {"bufferView": 0, "componentType": 5126, "type": "VEC3", "count": 3, "min": [0, 0, 0], "max": [1, 1, 0]},
            {"bufferView": 1, "componentType": 5126, "type": "VEC2", "count": 3},
            {"bufferView": 2, "componentType": 5125, "type": "SCALAR", "count": 3},
        ],
        "bufferViews": [{"buffer": 0, "byteOffset": offset, "byteLength": length}
                        for offset, length in ((0, 36), (36, 24), (60, 12), (72, len(PNG)))],
        "buffers": [{"byteLength": len(data)}],
    }
    if mode == "webp":
        doc["extensionsRequired"] = ["EXT_texture_webp"]
    encoded = json.dumps(doc).encode("utf-8")
    encoded += b" " * (-len(encoded) % 4)
    path.write_bytes(struct.pack("<4sIII4s", b"glTF", 2, 28 + len(encoded) + len(data), len(encoded), b"JSON")
                     + encoded + struct.pack("<I4s", len(data), b"BIN\0") + data)


def run_fake(path: Path, mode: str) -> int:
    print("test subprocess started", flush=True)
    if mode == "slow":
        time.sleep(60)
    if mode == "failure":
        path.write_text("partial output")
        return 7
    write_fixture(path, mode)
    path.with_suffix(".ply").write_text("discard this redundant mesh copy")
    return 0


def generate_fake(root: Path, image: Path, weights: Path, mode: str, timeout: str, *options: str) -> dict:
    args = trellis.parser().parse_args([
        "--jobs-root", str(root), "generate", "--image", str(image), "--name", "fixture",
        "--exe", sys.executable, "--models", str(weights), "--timeout", timeout, *options,
    ])

    def command(exe, job, reference, models, settings):
        return [str(exe), str(THIS), "_fake", str(job / "candidate.glb"), mode]

    options = {"--trellis2-mv", "--trellis2-mv-mode", "--output"} if len(args.image) > 1 else set()
    with patch.object(trellis, "worker_command", command), patch.object(trellis, "worker_options", return_value=options):
        return trellis.generate(root, args)


class TrellisWorkflowTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(prefix="trellis test ")
        self.addCleanup(self.temp.cleanup)
        base = Path(self.temp.name).resolve()
        self.root = base / "jobs"
        self.weights = base / "model weights"
        self.image = base / "reference image.png"
        self.output = base / "game assets" / "test.glb"
        self.image.write_bytes(PNG)
        self.weights.mkdir()
        for filename in trellis.WEIGHTS:
            (self.weights / filename).write_bytes(b"GGUF" + bytes(20))

    def generate(self, mode: str, timeout: str = "10") -> dict:
        return generate_fake(self.root, self.image, self.weights, mode, timeout)

    def test_success_and_promotion(self):
        result = self.generate("valid")
        self.assertEqual(result["state"], "succeeded", result)
        self.assertFalse(result["settings"]["face_target_supported"])
        self.assertEqual(result["settings"]["faces"], 165_000)
        self.assertEqual(result["artifact"]["triangles"], 1)
        job_id = result["job_id"]
        job = self.root / job_id
        self.assertEqual((job / "reference.png").read_bytes(), self.image.read_bytes())
        self.assertFalse((job / "candidate.ply").exists())
        self.assertIn("test subprocess started", (job / "worker.log").read_text())
        args = argparse.Namespace(job=job_id, output=str(self.output))
        result = trellis.promote(self.root, args)
        self.assertEqual(result["sha256"], trellis.sha256(self.output))
        self.assertEqual(self.output.read_bytes(), (job / "model.glb").read_bytes())
        with self.assertRaisesRegex(ValueError, "already exists"):
            trellis.promote(self.root, args)
        (job / "model.glb").write_bytes(b"altered")
        args.output = str(self.output.with_name("another.glb"))
        with self.assertRaisesRegex(ValueError, "hash differs"):
            trellis.promote(self.root, args)
        self.assertFalse(Path(args.output).exists())

    def test_face_target_is_only_passed_if_worker_advertises_it(self):
        required_help = "--models --seed --steps --res --atlas --gpu --webp --require-gpu --bg-removal"
        exe = Path(sys.executable)
        for suffix, expected in (("", False), (" --faces N", True), (" --faces-other", False)):
            with self.subTest(suffix=suffix):
                help_result = subprocess.CompletedProcess([], 0, "", required_help + suffix)
                with patch.object(trellis.subprocess, "run", return_value=help_result):
                    supported = "--faces" in trellis.worker_options(exe)
                self.assertEqual(supported, expected)
                settings = {"resolution": 512, "seed": 42, "faces": 20000, "atlas": 1024, "steps": 12,
                            "gpu": 0, "background": "auto", "face_target_supported": supported}
                command = trellis.worker_command(exe, self.root, "reference.png", self.weights, settings)
                self.assertEqual("--faces" in command, expected)

    def test_multiview_archives_ordered_views_and_uses_native_pose_free_mode(self):
        second = self.image.with_name("back profile.png")
        second.write_bytes(PNG)
        result = generate_fake(self.root, self.image, self.weights, "valid", "10",
                               "--image", str(second), "--fusion", "multidiffusion")
        self.assertEqual(result["state"], "succeeded", result)
        self.assertEqual([record["file"] for record in result["references"]], ["views/01.png", "views/02.png"])
        self.assertEqual([record["source"] for record in result["references"]], [str(self.image), str(second)])
        self.assertEqual(result["reference"], result["references"][0])
        job = Path(result["directory"])
        for record in result["references"]:
            self.assertEqual(trellis.sha256(job / record["file"]), record["sha256"])
        command = trellis.worker_command(Path(sys.executable), job, result["reference"]["file"], self.weights,
                                         result["settings"])
        self.assertEqual(command[1:7], ["--trellis2-mv", str(job / "views"), "--trellis2-mv-mode",
                                       "multidiffusion", "--output", str(job / "candidate.glb")])

    def test_multiview_is_rejected_before_reserving_a_job_on_single_image_worker(self):
        args = trellis.parser().parse_args([
            "generate", "--image", str(self.image), "--image", str(self.image), "--name", "fixture",
            "--exe", sys.executable, "--models", str(self.weights),
        ])
        with patch.object(trellis, "worker_options", return_value={"--view"}):
            with self.assertRaisesRegex(ValueError, "pose-free multi-image mode is unavailable"):
                trellis.generate(self.root, args)
        self.assertFalse(self.root.exists())

    def test_selects_alternate_configured_worker_only_for_multi_image(self):
        alternate = self.image.with_name("multi-view.exe")
        alternate.touch()
        setup = self.image.with_name("setup.json")
        setup.write_text(json.dumps({"exe": sys.executable, "models": str(self.weights),
                                     "runtime_revision": "single", "multiview_exe": alternate.name,
                                     "multiview_runtime_revision": "multi"}), encoding="utf-8")
        for multi_image, worker, revision in ((False, Path(sys.executable), "single"), (True, alternate, "multi")):
            args = trellis.parser().parse_args(["doctor", "--config", str(setup)])
            exe, models = trellis.paths(args, multi_image)
            self.assertEqual(exe, worker.resolve())
            self.assertEqual(models, self.weights)
            self.assertEqual(args.runtime_revision, revision)

    def test_failed_and_incompatible_exports_never_publish(self):
        for mode, detail in (("failure", "code 7"), ("invalid-index", "triangle index"), ("webp", "--webp off")):
            with self.subTest(mode=mode):
                result = self.generate(mode)
                self.assertEqual(result["state"], "failed", result)
                self.assertIn(detail, result["detail"])
                self.assertNotIn("artifact", result)
                self.assertFalse((Path(result["directory"]) / "model.glb").exists())

    def test_timeout_releases_job_slot(self):
        result = self.generate("slow", "1")
        self.assertEqual(result["state"], "timed_out", result)
        self.assertEqual(self.generate("valid")["state"], "succeeded")

    def test_large_master_requires_standalone(self):
        result = self.generate("large")
        self.assertEqual(result["state"], "failed", result)
        self.assertIn("32 MiB", result["detail"])
        self.assertFalse((Path(result["directory"]) / "model.glb").exists())

        result = generate_fake(self.root, self.image, self.weights, "large", "10", "--standalone")
        self.assertEqual(result["state"], "succeeded", result)
        self.assertTrue(result["settings"]["standalone"])
        self.assertGreater(result["artifact"]["bytes"], trellis.glb.MAX_GLB_BYTES)
        self.assertTrue((Path(result["directory"]) / "model.glb").is_file())

        result = generate_fake(self.root, self.image, self.weights, "invalid-index", "10", "--standalone")
        self.assertEqual(result["state"], "failed", result)
        self.assertIn("triangle index", result["detail"])

    def test_concurrent_supervisor_reports_and_cancels_job(self):
        command = [sys.executable, str(THIS), "_generate", str(self.root), str(self.image), str(self.weights)]
        with subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True) as process:
            try:
                deadline = time.monotonic() + 10
                args = argparse.Namespace(job=None)
                while True:
                    jobs = trellis.status(self.root, args)["jobs"]
                    if jobs:
                        break
                    self.assertIsNone(process.poll(), "generator exited before creating a job")
                    self.assertLess(time.monotonic(), deadline, "running job did not appear")
                    time.sleep(0.1)
                args.job = jobs[0]["job_id"]
                self.assertEqual(jobs[0]["state"], "running")
                with self.assertRaisesRegex(ValueError, "another TRELLIS job"):
                    self.generate("valid")
                self.assertEqual(trellis.cancel(self.root, args)["state"], "cancel_requested")
                stdout, stderr = process.communicate(timeout=10)
                self.assertEqual(process.returncode, 0, stderr)
                self.assertEqual(json.loads(stdout)["state"], "cancelled")
                self.assertEqual(trellis.status(self.root, args)["state"], "cancelled")
            finally:
                if process.poll() is None:
                    process.kill()


if __name__ == "__main__":
    if sys.argv[1:2] == ["_fake"]:
        raise SystemExit(run_fake(Path(sys.argv[2]), sys.argv[3]))
    if sys.argv[1:2] == ["_generate"]:
        print(json.dumps(generate_fake(*(Path(value) for value in sys.argv[2:5]), "slow", "30")))
    else:
        unittest.main()
