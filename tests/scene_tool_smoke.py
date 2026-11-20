"""Check staged scene edits, stable prefab bindings and guarded publication."""

import argparse
import json
from pathlib import Path
import subprocess
import sys
import tempfile


ROOT = Path(__file__).resolve().parents[1]


def require(condition, message):
    if not condition:
        raise AssertionError(message)


def run(tool, *args, error=None):
    command = [sys.executable, ROOT / "tools" / "scene_tool.py", "--tool", tool, *args]
    result = subprocess.run(command, capture_output=True, text=True, encoding="utf-8")
    if error:
        require(result.returncode != 0 and error in result.stderr, result.stderr)
        return None
    require(result.returncode == 0, result.stderr)
    return json.loads(result.stdout)


def write_patch(path, operations):
    path.write_text(json.dumps({"version": 1, "operations": operations}), encoding="utf-8")


def verify(tool, output):
    original = output / "base.wescene"
    prefab = output / "ground.weprefab"
    result = output / "candidate.wescene"
    patch = output / "change.json"
    run(tool, "new", original)
    baseline = original.read_bytes()
    graph = run(tool, "inspect", original)
    require(graph["views"] == ["camera"], "Saved primary camera is missing")
    nodes = {node["id"]: node for node in graph["nodes"]}
    require(nodes["ground"]["hasCollider"] and nodes["ground.body"]["bodyRegistered"],
            "Starter collision was not registered")
    run(tool, "capture-prefab", original, "ground", prefab)
    operations = [
        {"op": "place_prefab", "id": "prop", "prefab": prefab.name,
         "position": [5, -1, 1]},
        {"op": "set_property", "id": "prop:ground.mesh", "key": "mesh.color.0", "value": 0.75},
        {"op": "set_property", "id": "prop", "key": "node.name", "value": "Förgrund"},
        {"op": "add_actor", "id": "group", "position": [2, 0, 0]},
        {"op": "add_actor", "id": "marker", "position": [5, -1, 1]},
        {"op": "reparent", "id": "marker", "parent": "group"},
    ]
    write_patch(patch, operations)
    preview = run(tool, "apply", original, patch)
    require(preview["dryRun"] and not result.exists(), "Dry run published a file")
    require(preview["operations"][1]["after"]["properties"]["mesh.color.0"]["value"] == 0.75,
            "Typed material tint was not staged")
    run(tool, "apply", original, patch, "--expect-source", preview["sourceSha256"],
        "--expect-result", preview["resultSha256"], "--output", result)
    require(run(tool, "validate", result)["valid"], "Published archive did not validate")
    graph = run(tool, "inspect", result)
    nodes = {node["id"]: node for node in graph["nodes"]}
    require(nodes["prop"]["name"] == "Förgrund", "UTF-8 property did not round trip")
    require(nodes["marker"]["parent"] == "group" and nodes["marker"]["transform"]["position"] == [3, -1, 1],
            "Keep-world reparent did not preserve the authored position")
    require(nodes["prop.prefab"]["prefab"]["bindings"]["ground.mesh"] == "prop:ground.mesh",
            "Prefab member saved identity did not round trip")
    require(original.read_bytes() == baseline, "Source archive changed")
    run(tool, "apply", original, patch, "--output", result, error="Output already exists")
    run(tool, "apply", original, patch, "--expect-source", "0" * 64, error="Input archive changed")
    run(tool, "apply", original, patch, "--expect-result", "0" * 64, error="Candidate archive changed")
    failed = output / "failed.wescene"
    operations.append({"op": "set_property", "id": "prop", "key": "node.name", "value": False})
    write_patch(patch, operations)
    run(tool, "apply", original, patch, "--output", failed, error="Operation 7")
    require(not failed.exists() and original.read_bytes() == baseline,
            "Rejected patch published output or modified its source")


def verify_rebind(tool, cooker, output):
    fixture = ROOT / "tests" / "fixtures" / "cook-grid.glb"
    mesh = output / "original.wecook"
    replacement = output / "replacement.wecook"
    for target, scale in ((mesh, "1"), (replacement, "2")):
        subprocess.run([cooker, "mesh", fixture, target, fixture.parent,
                        output / "companions", "off", "--scale", scale], check=True)
    source = output / "base.wescene"
    placed = output / "placed.wescene"
    with_prefab = output / "with-prefab.wescene"
    prefab = output / "panel.weprefab"
    revised = output / "revised.wescene"
    patch = output / "meshes.json"
    write_patch(patch, [
        {"op": "place_mesh", "id": "p1", "mesh": mesh.name, "asset": "level/panel",
         "position": [1, 2, 3], "collision": "static-mesh"},
        {"op": "place_mesh", "id": "p2", "mesh": mesh.name, "asset": "level/panel",
         "position": [5, 6, 7]},
        {"op": "place_mesh", "id": "untagged", "mesh": mesh.name, "position": [9, 9, 9]},
        {"op": "set_property", "id": "p1.mesh", "key": "mesh.color.0", "value": 0.5},
    ])
    run(tool, "apply", source, patch, "--output", placed)
    require(run(tool, "inspect", placed, "--id", "p1")["nodes"][0]["logicalAsset"] == "level/panel",
            "Asset provenance was not persisted")
    before_body = run(tool, "inspect", placed, "--id", "p1.collider")["nodes"][0]["collider"]["bounds"]
    run(tool, "capture-prefab", placed, "p1", prefab)
    write_patch(patch, [{"op": "place_prefab", "id": "p3", "prefab": prefab.name,
                         "position": [-1, 2, 3]}])
    run(tool, "apply", placed, patch, "--output", with_prefab)
    write_patch(patch, [{"op": "rebind_asset", "asset": "level/panel", "mesh": replacement.name}])
    result = run(tool, "apply", with_prefab, patch, "--output", revised)
    changes = result["operations"][0]["placements"]
    require([entry["after"]["id"] for entry in changes] == ["p1.mesh", "p2.mesh", "p3.mesh"],
            "Logical asset rebind did not identify the direct and prefab placements")
    require(changes[0]["after"]["properties"]["mesh.color.0"]["value"] == 0.5,
            "Replacement lost a per-placement value")
    for entry in changes:
        before, after = entry["before"], entry["after"]
        require(before["transform"] == after["transform"] and before["parent"] == after["parent"] and
                before["mesh"]["bounds"] != after["mesh"]["bounds"], "Placement/properties or geometry changed unexpectedly")
    after_body = run(tool, "inspect", revised, "--id", "p1.collider")["nodes"][0]["collider"]["bounds"]
    require(before_body != after_body == changes[0]["after"]["mesh"]["bounds"],
            "Managed collision shape was not updated")
    require(not run(tool, "inspect", revised, "--id", "p2")["nodes"][0]["hasCollider"],
            "Replacement added collision to a visual-only placement")
    write_patch(patch, [{"op": "rebind_asset", "asset": "missing/asset", "mesh": replacement.name}])
    run(tool, "apply", revised, patch, error="has no placements")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--tool", type=Path, required=True)
    parser.add_argument("--cooker", type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="we-scene-tool-") as folder:
        tool = args.tool.resolve(strict=True)
        verify(tool, Path(folder))
        if args.cooker:
            verify_rebind(tool, args.cooker.resolve(strict=True), Path(folder))
    print("Scene CLI smoke passed")


if __name__ == "__main__":
    main()
