"""Exercise asset cooking, archive editing and fixed-view validation together."""

import argparse
import json
from pathlib import Path
import shutil
import subprocess
import sys


ROOT = Path(__file__).resolve().parents[1]


def run(*arguments, fail=False):
    result = subprocess.run([sys.executable, *map(str, arguments)], cwd=ROOT,
                            capture_output=True, text=True, timeout=300)
    if (result.returncode != 0) != fail:
        raise RuntimeError(f"{arguments[0]} exited with {result.returncode}\n"
                           f"{result.stdout}\n{result.stderr}")
    return result.stdout


def write_json(path, value):
    path.write_text(json.dumps(value, indent=2) + "\n", encoding="utf-8")


def check(condition, message):
    if not condition:
        raise RuntimeError(message)


def verify_capture_changes(output):
    from PIL import Image, ImageChops

    reports = {label: json.loads((output / label / "scene-validation.json").read_text(encoding="utf-8"))
               for label in ("before", "after")}
    before = reports["before"]["backends"]
    after = reports["after"]["backends"]
    check(before and before.keys() == after.keys(), "Capture renderer coverage changed")
    differences = {}
    for backend in before:
        views = [{view["cameraId"]: view["capture"]["file"]
                  for view in report[backend]["views"]} for report in (before, after)]
        check(views[0] and views[0].keys() == views[1].keys(), f"{backend} capture views changed")
        differences[backend] = {}
        for camera in views[0]:
            with Image.open(output / "before" / views[0][camera]) as a, \
                    Image.open(output / "after" / views[1][camera]) as b:
                delta = ImageChops.difference(a.convert("RGB"), b.convert("RGB"))
                red, green, blue = delta.split()
                maximum = ImageChops.lighter(ImageChops.lighter(red, green), blue)
                differences[backend][camera] = sum(maximum.histogram()[17:])
        check(max(differences[backend].values()) >= 100, f"{backend} renders did not show the larger panel")
    write_json(output / "pixel-changes.json", differences)


def pipeline(args):
    output = args.evidence.resolve()
    output.mkdir(parents=True, exist_ok=False)
    for filename in ("cook-grid.glb", "uv-colors.png"):
        shutil.copyfile(ROOT / "tests" / "fixtures" / filename, output / filename)

    recipe = output / "recipe.json"
    panel = {"id": "level/panel", "kind": "mesh", "source": "cook-grid.glb",
             "provenance": {"provider": "local", "reference": "WebEngine cook-grid fixture"},
             "settings": {"scale": 0.55, "axes": "gltf", "lods": False,
                          "collision": "static-mesh", "materials": [{"slot": 0, "roughness": 0.7}]}}
    trim = {"id": "level/trim", "kind": "mesh", "source": "cook-grid.glb",
            "settings": {"scale": 0.3, "lods": False}}

    def cook():
        write_json(recipe, {"version": 1, "assets": [panel, trim]})
        return json.loads(run("tools/scene_asset_recipe.py", "--recipe", recipe,
                              "--asset", panel["id"], "--cache", output / "cache",
                              "--output", output / "package", "--cooker", args.cooker.resolve()))

    def scene(*arguments, fail=False):
        return run("tools/scene_tool.py", "--tool", args.tool.resolve(), *arguments, fail=fail)

    base = output / "base.wescene"
    placed = output / "placed.wescene"
    rebound = output / "rebound.wescene"
    patch = output / "patch.json"
    first = cook()
    check(first["compiled"] == 2, "Fresh package must compile both independent objects")
    scene("new", base)
    source = base.read_bytes()
    write_json(patch, {"version": 1, "operations": [
        {"op": "set_transform", "id": "camera", "position": [2.5, 3.0, -3.25]},
        {"op": "place_mesh", "id": "panel", "asset": first["id"], "mesh": first["mesh"],
         "position": [-0.6, 1.0, 0.0], "collision": first["collision"]},
        {"op": "set_property", "id": "panel.mesh", "key": "mesh.color.0", "value": 0.42},
        {"op": "place_mesh", "id": "panel-copy", "asset": first["id"], "mesh": first["mesh"],
         "position": [0.9, 1.0, 0.0], "collision": first["collision"]},
    ]})
    preview = scene("apply", base, patch)
    (output / "preview.json").write_text(preview, encoding="utf-8")
    check(base.read_bytes() == source and not placed.exists(), "Dry run changed the source")
    hashes = json.loads(preview)
    scene("apply", base, patch, "--expect-source", hashes["sourceSha256"],
          "--expect-result", hashes["resultSha256"], "--output", placed)
    scene("validate", placed)
    original = placed.read_bytes()
    prefab = output / "panel.weprefab"
    scene("capture-prefab", placed, "panel", prefab)
    prefab_scene = output / "prefab.wescene"
    write_json(patch, {"version": 1, "operations": [
        {"op": "place_prefab", "id": "prefab-panel", "prefab": prefab.name, "position": [0, 1, 0]},
    ]})
    scene("apply", base, patch, "--output", prefab_scene)
    scene("validate", prefab_scene)

    def inspect(archive, saved_id):
        return json.loads(scene("inspect", archive, "--id", saved_id))["nodes"][0]

    check(inspect(prefab_scene, "prefab-panel")["transform"]["position"] == [0, 1, 0],
          "Prefab did not preserve its requested placement")
    panel["settings"]["scale"] = 0.85
    second = cook()
    check(second["compiled"] == 1 and second["cacheHits"] == 1, "Reimport must reuse the independent asset")
    check(first["sha256"] != second["sha256"] and Path(first["mesh"]).is_file(),
          "Reimport must publish a fresh mesh and preserve the previous immutable object")
    operations = [{"op": "rebind_asset", "asset": second["id"], "mesh": second["mesh"],
                   "collision": second["collision"]}]
    write_json(patch, {"version": 1, "operations": [*operations,
               {"op": "set_property", "id": "missing", "key": "mesh.color.0", "value": 0.5}]})
    scene("apply", placed, patch, "--output", rebound, fail=True)
    check(placed.read_bytes() == original and not rebound.exists(), "A failed patch published a candidate")
    write_json(patch, {"version": 1, "operations": operations})
    scene("apply", placed, patch, "--output", rebound)
    scene("validate", rebound)
    for saved_id in ("panel", "panel-copy"):
        before, after = (inspect(archive, f"{saved_id}.mesh") for archive in (placed, rebound))
        for field in ("id", "parent", "transform", "properties"):
            check(before[field] == after[field], f"Reimport changed {field} for {saved_id}")
        actor = inspect(rebound, saved_id)
        check(inspect(placed, saved_id)["transform"] == actor["transform"] and
              actor["logicalAsset"] == second["id"], f"Reimport changed placement or logical asset for {saved_id}")
    check(placed.read_bytes() == original and rebound.read_bytes() != original, "Undo archive or reimport missing")

    hosts = []
    if args.exe:
        hosts.extend(("--exe", args.exe.resolve()))
    if args.site:
        hosts.extend(("--site", args.site.resolve()))
        if args.browser:
            hosts.extend(("--browser", args.browser.resolve()))
        hosts.extend(f"--browser-arg={flag}" for flag in args.browser_arg)
    if hosts:
        for label, archive in (("before", placed), ("after", rebound)):
            print(run("scripts/scene-validation-smoke.py", "--scene", archive,
                      "--evidence", output / label, "--samples", args.samples,
                      "--require-collider", "panel", "--require-collider", "panel-copy",
                      *hosts), end="")
        verify_capture_changes(output)
    print(f"Scene pipeline passed. Evidence: {output}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--tool", type=Path, required=True)
    parser.add_argument("--cooker", type=Path, required=True)
    parser.add_argument("--evidence", type=Path, required=True)
    parser.add_argument("--exe", type=Path)
    parser.add_argument("--site", type=Path)
    parser.add_argument("--browser", type=Path, help="Chromium executable override")
    parser.add_argument("--browser-arg", action="append", default=[], help="Chromium launch flag")
    parser.add_argument("--samples", type=int, default=48)
    pipeline(parser.parse_args())


if __name__ == "__main__":
    main()
