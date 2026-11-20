"""Exercise authored mesh settings against the native cooker."""

import argparse
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

from cook_assets import digest
from scene_asset_recipe import binding


TOOLS = Path(__file__).resolve().parent
FIXTURES = TOOLS.parent / "tests" / "fixtures"
COOKER = os.environ.get("WEBENGINE_ASSET_COOKER")


def translated_model(glb):
    size = struct.unpack_from("<I", glb, 12)[0]
    document = json.loads(glb[20:20 + size])
    document["nodes"][0]["translation"] = [0.5, 0.0, 0.0]
    encoded = json.dumps(document, separators=(",", ":")).encode("ascii")
    encoded += b" " * (-len(encoded) % 4)
    remainder = glb[20 + size:]
    return struct.pack("<4sIII4s", b"glTF", 2, 20 + len(encoded) + len(remainder),
                       len(encoded), b"JSON") + encoded + remainder


class SceneAssetRecipeTests(unittest.TestCase):
    def setUp(self):
        if not COOKER:
            self.skipTest("Pass --cooker or set WEBENGINE_ASSET_COOKER")
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)
        self.cache = self.root / "cache"
        self.package = self.root / "package"
        self.recipe = self.root / "scene.json"
        self.manifest = self.package / "manifest.wecook"
        grid = (FIXTURES / "cook-grid.glb").read_bytes()
        (self.root / "grid.glb").write_bytes(grid)
        (self.root / "unchanged.glb").write_bytes(grid)
        (self.root / "uv-colors.png").write_bytes((FIXTURES / "uv-colors.png").read_bytes())
        self.mesh = {
            "id": "town/building", "kind": "mesh", "source": "grid.glb",
            "provenance": {"provider": "local", "reference": "Grid fixture"},
            "settings": {"lods": False},
        }
        self.assets = [self.mesh, {"id": "town/unchanged", "kind": "mesh", "source": "unchanged.glb"}]

    def write_recipe(self):
        self.recipe.write_text(json.dumps({"version": 1, "assets": self.assets}), encoding="utf-8")

    def cook(self, name="town/building"):
        self.write_recipe()
        return binding(self.recipe, self.cache, self.package, COOKER, name)

    def test_settings_change_only_selected_object(self):
        original = self.cook()
        self.assertEqual(original["compiled"], 2)
        unchanged = self.cook("town/unchanged")

        self.mesh["settings"].update({
            "scale": 2.5, "axes": "z-up", "collision": "static-mesh",
            "materials": [{"slot": 0, "baseColor": [0.2, 0.4, 0.6], "roughness": 0.3, "metallic": 0.7}],
        })
        changed = self.cook()
        self.assertEqual((changed["compiled"], changed["cacheHits"]), (1, 1))
        self.assertEqual(changed["id"], original["id"])
        self.assertNotEqual(changed["sha256"], original["sha256"])
        self.assertEqual(digest(Path(original["mesh"]).read_bytes()), original["sha256"])
        self.assertEqual(digest(Path(changed["mesh"]).read_bytes()), changed["sha256"])
        self.assertEqual(changed["size"], Path(changed["mesh"]).stat().st_size)
        self.assertEqual(changed["collision"], "static-mesh")
        self.assertEqual(changed["provenance"], self.mesh["provenance"])
        self.assertEqual(changed["settings"], self.mesh["settings"])
        self.assertEqual(self.cook("town/unchanged")["sha256"], unchanged["sha256"])

        # The provider reference is authoring metadata, independent of cooked bytes.
        self.mesh["provenance"]["reference"] = "Reviewed grid"
        self.write_recipe()
        result = subprocess.run([
            sys.executable, TOOLS / "scene_asset_recipe.py", "--recipe", self.recipe,
            "--asset", changed["id"], "--cache", self.cache, "--output", self.package,
            "--cooker", COOKER,
        ], check=True, text=True, capture_output=True)
        resolved = json.loads(result.stdout)
        self.assertEqual((resolved["compiled"], resolved["cacheHits"]), (0, 2))
        self.assertEqual(resolved["sha256"], changed["sha256"])
        self.assertEqual(resolved["provenance"]["reference"], "Reviewed grid")

        # A regenerated model can replace the source without changing its logical ID.
        source = self.root / "grid.glb"
        source.write_bytes(translated_model(source.read_bytes()))
        reimported = self.cook()
        self.assertEqual((reimported["compiled"], reimported["cacheHits"]), (1, 1))
        self.assertEqual(reimported["id"], original["id"])
        self.assertNotEqual(reimported["sha256"], changed["sha256"])

    def test_invalid_settings_do_not_publish(self):
        self.cook()
        previous = self.manifest.read_bytes()
        for settings in (
            {"scale": 0}, {"axes": "left-handed"}, {"collision": "convex"}, {"lods": 1},
            {"materials": [{"slot": 0, "roughness": 2}]},
            {"materials": [{"slot": 0, "roughness": 0.2}, {"slot": 0, "metallic": 0.3}]},
        ):
            with self.subTest(settings=settings):
                self.mesh["settings"] = settings
                with self.assertRaises(ValueError):
                    self.cook()
                self.assertEqual(self.manifest.read_bytes(), previous)

        self.mesh["settings"] = {"materials": [{"slot": 65535, "roughness": 0.2}]}
        with self.assertRaises(subprocess.CalledProcessError):
            self.cook()
        self.assertEqual(self.manifest.read_bytes(), previous)

        self.mesh["settings"] = {"lods": False}
        with self.assertRaisesRegex(ValueError, "No mesh with logical ID"):
            self.cook("town/missing")
        self.assertEqual(self.manifest.read_bytes(), previous)

        self.mesh["source"] = "morph.glb"
        (self.root / "morph.glb").write_bytes((FIXTURES / "static_instances.glb").read_bytes())
        self.mesh["settings"] = {"scale": 2}
        with self.assertRaises(subprocess.CalledProcessError):
            self.cook()
        self.assertEqual(self.manifest.read_bytes(), previous)

    def test_each_mesh_bake_setting_changes_the_payload(self):
        baseline = self.cook()
        variants = (
            {"scale": 2}, {"axes": "z-up"}, {"lods": True},
            {"materials": [{"slot": 0, "baseColor": [0.2, 0.4, 0.6]}]},
            {"materials": [{"slot": 0, "roughness": 0.3}]},
            {"materials": [{"slot": 0, "metallic": 0.7}]},
        )
        for variant in variants:
            with self.subTest(variant=variant):
                self.mesh["settings"] = {"lods": False, **variant}
                result = self.cook()
                self.assertNotEqual(result["sha256"], baseline["sha256"])

        self.mesh["settings"] = {"lods": False, "collision": "static-mesh"}
        collision = self.cook()
        self.assertEqual(collision["sha256"], baseline["sha256"])
        self.assertEqual(collision["collision"], "static-mesh")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(add_help=False)
    parser.add_argument("--cooker", type=Path, required=True)
    options, remaining = parser.parse_known_args()
    COOKER = options.cooker.resolve(strict=True)
    unittest.main(argv=[sys.argv[0], *remaining])
