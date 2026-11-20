"""End-to-end cooker and build-cache tests. Run with --cooker path/to/asset_cook."""

import argparse
from concurrent.futures import ThreadPoolExecutor
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch
import zlib

import cook_assets as package
from stage_cooked_package import stage_package


FIXTURES = Path(__file__).resolve().parents[1] / "tests" / "fixtures"
COOKER = os.environ.get("WEBENGINE_ASSET_COOKER")


def solid_png(red):
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))

    header = struct.pack(">2I5B", 4, 4, 8, 6, 0, 0, 0)
    scanline = bytes([0]) + bytes([red, 0, 0, 255]) * 4
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header)
            + chunk(b"IDAT", zlib.compress(scanline * 4)) + chunk(b"IEND", b""))


class CookerTests(unittest.TestCase):
    def setUp(self):
        if not COOKER:
            self.skipTest("Pass --cooker or set WEBENGINE_ASSET_COOKER")
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.recipe = self.root / "recipe.json"
        self.cache = self.root / "cache"
        self.output = self.root / "release"
        self.texture = self.root / "uv-colors.png"
        self.manifest = self.output / "manifest.wecook"
        for name in ("uv-colors.png", "static_instances.glb", "external_texture.glb"):
            shutil.copyfile(FIXTURES / name, self.root / name)
        (self.root / "land.png").write_bytes(solid_png(32))
        self.assets = [
            {"id": "scene/model", "kind": "mesh", "source": "external_texture.glb"},
            {"id": "scene/entrance", "kind": "mesh", "source": "static_instances.glb",
             "dependencies": ["scene/model"]},
            {"id": "surface", "kind": "texture", "source": "uv-colors.png"},
            {"id": "terrain/2", "kind": "terrain", "source": "land.png",
             "settings": {"chunkCells": 2, "page": 2}},
        ]
        self.write_recipe()

    def write_recipe(self):
        self.recipe.write_text(json.dumps({"version": 1, "assets": self.assets}), encoding="utf8")

    def build(self):
        return package.cook(self.recipe, self.cache, self.output, COOKER)

    def read_manifest(self):
        header, *rows = self.manifest.read_text().splitlines()
        self.assertEqual(header, "WECOOK\t1")
        hashes = {}
        for row in rows:
            name, kind, sha, size, *_ = row.split("\t")
            path = self.output / "objects" / (sha + ".wecook")
            self.assertEqual(package.digest(path.read_bytes()), sha)
            self.assertEqual(path.stat().st_size, int(size))
            subprocess.run([COOKER, "validate", kind, path], check=True)
            hashes[name] = sha
        return hashes

    def test_dependencies_and_recovery(self):
        self.assertEqual(self.build(), (0, 4))
        original = self.read_manifest()
        self.assertEqual(self.build(), (4, 0))
        old_texture = self.texture.read_bytes()
        self.texture.write_bytes(solid_png(192))
        self.assertEqual(self.build(), (1, 3))
        changed = self.read_manifest()
        self.assertNotEqual(changed["surface"], original["surface"])
        self.assertNotEqual(changed["scene/model"], original["scene/model"])
        self.assertEqual(changed["terrain/2"], original["terrain/2"])
        self.texture.write_bytes(old_texture)
        self.assertEqual(self.build(), (4, 0))
        self.assertEqual(self.read_manifest(), original)
        with patch.object(package, "COOK_VERSION", package.COOK_VERSION + 1):
            self.assertEqual(self.build(), (0, 4))
            self.assertEqual(self.read_manifest(), original)
        self.assets[3]["settings"]["maxHeight"] = 4
        self.write_recipe()
        self.assertEqual(self.build(), (3, 1))
        self.assertNotEqual(self.read_manifest()["terrain/2"], original["terrain/2"])

        # Damage a same-sized cache object; the next build repairs it and any
        # damaged package object without trusting metadata or modifying other IDs.
        for directory in (self.cache, self.output):
            path = directory / "objects" / (original["surface"] + ".wecook")
            path.write_bytes(b"?" * path.stat().st_size)
        self.assertEqual(self.build(), (3, 1))
        self.assertEqual(self.read_manifest()["surface"], original["surface"])

    def test_failed_and_interrupted_builds_preserve_release(self):
        self.build()
        previous = self.manifest.read_bytes()
        self.texture.unlink()
        with self.assertRaises((subprocess.CalledProcessError, FileNotFoundError)):
            self.build()
        self.assertEqual(previous, self.manifest.read_bytes())
        self.read_manifest()
        self.texture.write_bytes(solid_png(128))
        real_replace = package.os.replace

        def interrupt(src, dest):
            if dest == self.manifest:
                raise InterruptedError("interrupt just before switching manifests")
            return real_replace(src, dest)

        with patch.object(package.os, "replace", side_effect=interrupt):
            with self.assertRaises(InterruptedError):
                self.build()
        self.assertEqual(previous, self.manifest.read_bytes())
        self.read_manifest()
        self.assertEqual(self.build(), (4, 0))
        self.assertNotEqual(previous, self.manifest.read_bytes())

    def test_concurrent_builds(self):
        with ThreadPoolExecutor(2) as executor:
            futures = [executor.submit(self.build) for _ in range(2)]
            for future in futures:
                self.assertEqual(sum(future.result()), 4)
        self.read_manifest()
        self.assertEqual(self.build(), (4, 0))

    def test_invalid_graph(self):
        self.assets[0]["dependencies"] = ["scene/entrance"]
        self.write_recipe()
        with self.assertRaises(ValueError):
            self.build()
        self.assertFalse(self.manifest.exists())

    def test_release_stages_only_referenced_objects(self):
        self.build()
        previous = self.read_manifest()
        self.texture.write_bytes(solid_png(128))
        self.build()
        release = self.root / "first-launch"
        stage_package(self.output, release)
        current = self.read_manifest()
        self.assertEqual({p.stem for p in (release / "objects").iterdir()}, set(current.values()))
        self.assertEqual((release / "manifest.wecook").read_bytes(), self.manifest.read_bytes())
        self.assertTrue((self.output / "objects" / (previous["surface"] + ".wecook")).is_file())
        self.assertNotIn(previous["surface"], current.values())
        with self.assertRaises(FileExistsError):
            stage_package(self.output, release)

        damaged = self.output / "objects" / (current["surface"] + ".wecook")
        damaged.write_bytes(bytes(damaged.stat().st_size))
        failed = self.root / "failed-release"
        with self.assertRaises(ValueError):
            stage_package(self.output, failed)
        self.assertFalse(failed.exists())


if __name__ == "__main__":
    parser = argparse.ArgumentParser(add_help=False)
    parser.add_argument("--cooker", type=Path, required=True)
    config, remaining = parser.parse_known_args()
    COOKER = config.cooker.resolve(strict=True)
    unittest.main(argv=[sys.argv[0], *remaining])
