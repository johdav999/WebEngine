"""Cook game-owned JSON recipes into an immutable WebEngine package directory."""

import argparse
from dataclasses import dataclass
import hashlib
import json
import math
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import time


MIB = 1024 * 1024
MAX_SOURCE = 32 * MIB
MAX_PAYLOAD = 256 * MIB
MAX_MANIFEST = 4 * MIB
COOK_VERSION = 1
SHA = re.compile(r"[0-9a-f]{64}")
ID = re.compile(r"[A-Za-z0-9_./-]{1,1024}")


@dataclass(frozen=True)
class RecipeAsset:
    kind: str
    source: Path
    arguments: list
    dependencies: list
    settings: dict
    provenance: dict


@dataclass(frozen=True)
class CookedOutput:
    settings: dict
    provenance: dict
    path: Path
    sha256: str
    size: int


def digest(data):
    return hashlib.sha256(data).hexdigest()


def canonical(value):
    return json.dumps(value, sort_keys=True, separators=(",", ":"), allow_nan=False).encode("utf-8")


def limited_read(path, limit):
    with path.open("rb") as stream:
        size = os.fstat(stream.fileno()).st_size
        if not 1 <= size <= limit:
            raise ValueError(f"Empty or oversized file: {path}")
        data = stream.read(size + 1)
    if len(data) != size:
        raise ValueError(f"File changed during read: {path}")
    return data


def publish(path, data):
    path.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.NamedTemporaryFile(dir=path.parent, prefix=".cook-", delete=False) as stream:
        staged = Path(stream.name)
        try:
            stream.write(data)
            stream.flush()
            os.fsync(stream.fileno())
        except BaseException:
            stream.close()
            staged.unlink(missing_ok=True)
            raise
    try:
        # A concurrent Windows reader can briefly hold the closed object's name.
        for attempt in range(8):
            try:
                os.replace(staged, path)
                break
            except PermissionError:
                if attempt == 7:
                    raise
                time.sleep(0.01 * (attempt + 1))
    finally:
        staged.unlink(missing_ok=True)


def verified(path, expected_hash, expected_size):
    try:
        if path.stat().st_size != expected_size:
            return None
        data = limited_read(path, MAX_PAYLOAD)
        if digest(data) == expected_hash:
            return data
    except (FileNotFoundError, ValueError):
        pass
    return None


def put_object(root, payload_hash, data):
    path = root / "objects" / (payload_hash + ".wecook")
    if verified(path, payload_hash, len(data)) is None:
        publish(path, data)


def get_record(path):
    # A damaged build-cache record is a miss. Never use unverified metadata.
    try:
        envelope = json.loads(limited_read(path, MIB))
        record = envelope["record"]
        if digest(canonical([path.stem, record])) == envelope["sha256"]:
            return record
    except (FileNotFoundError, ValueError, KeyError, TypeError):
        pass
    return None


def set_record(path, record):
    publish(path, canonical({"record": record, "sha256": digest(canonical([path.stem, record]))}))


def keys(value, allowed):
    if not isinstance(value, dict) or value.keys() - set(allowed):
        raise ValueError(f"Expected object with fields from {', '.join(allowed)}")


def valid_id(value):
    return (isinstance(value, str) and ID.fullmatch(value)
            and all(part not in ("", ".", "..") for part in value.split("/")))


def finite_range(value, low, high):
    return type(value) in (int, float) and low <= value <= high


def material_arguments(overrides):
    if not isinstance(overrides, list) or len(overrides) > 256:
        raise ValueError("Expected up to 256 material overrides")
    fields = {"baseColor": 3, "roughness": 1, "metallic": 1}
    slots = {}
    for override in overrides:
        keys(override, ("slot", *fields))
        slot = override.get("slot")
        if type(slot) is not int or not 0 <= slot < 65536 or slot in slots or len(override) < 2:
            raise ValueError("Expected unique material slot and at least one factor")
        slots[slot] = override

    args = []
    for slot, override in sorted(slots.items()):
        for field, count in fields.items():
            if field not in override:
                continue
            value = override[field]
            factors = [value] if count == 1 else value
            if (not isinstance(factors, list) or len(factors) != count
                    or not all(finite_range(factor, 0, 1) for factor in factors)):
                raise ValueError(f"Invalid {field} for material slot {slot}: expected {count} factors in [0, 1]")
            args.extend(["--" + field, str(slot), *(str(float(factor)) for factor in factors)])
    return args


def settings_args(kind, settings):
    if kind == "mesh":
        keys(settings, ["lods", "scale", "axes", "materials", "collision"])
        lods = settings.get("lods")
        if "lods" in settings and type(lods) is not bool:
            raise ValueError("lods must be boolean")
        scale = settings.get("scale", 1)
        if not finite_range(scale, 0.000001, 1000000):
            raise ValueError("scale must be in [0.000001, 1000000]")
        axes = settings.get("axes", "gltf")
        if axes not in ("gltf", "z-up"):
            raise ValueError("axes must be gltf or z-up")
        collision = settings.get("collision", "none")
        if collision not in ("none", "static-mesh"):
            raise ValueError("collision must be none or static-mesh")
        arguments = [{None: "auto", True: "on", False: "off"}[lods]]
        if scale != 1:
            arguments.extend(["--scale", str(float(scale))])
        if axes != "gltf":
            arguments.extend(["--axes", axes])
        if collision != "none":
            arguments.extend(["--collision", collision])
        arguments.extend(material_arguments(settings.get("materials", [])))
        return arguments
    if kind == "texture":
        keys(settings, [])
        return []
    if kind != "terrain":
        raise ValueError(f"Unknown kind {kind}")
    if settings.get("format") == "page":
        keys(settings, ["format"])
        return ["page"]
    keys(settings, ["format", "page", "chunkCells", "minHeight", "maxHeight",
                    "spacing", "textureMeters", "lodLevels"])
    if settings.get("format", "heightmap") != "heightmap":
        raise ValueError("Expected terrain format heightmap or page")
    spacing = settings.get("spacing", [1, 1])
    if not isinstance(spacing, list) or len(spacing) != 2:
        raise ValueError("Expected two horizontal spacing values")
    page, chunk, levels = (settings.get("page", 0), settings.get("chunkCells", 32),
                           settings.get("lodLevels", 3))
    if any(type(v) is not int for v in (page, chunk, levels)):
        raise ValueError("page, chunkCells and lodLevels must be integers")
    numbers = [page, chunk, settings.get("minHeight", 0), settings.get("maxHeight", 1),
               *spacing, settings.get("textureMeters", 4), levels]
    if any(type(v) not in (int, float) or not math.isfinite(v) for v in numbers):
        raise ValueError("Expected finite terrain settings")
    return ["heightmap", *map(str, numbers)]


def unique_fields(fields):
    result = {}
    for key, value in fields:
        if key in result:
            raise ValueError(f"Duplicate JSON field: {key}")
        result[key] = value
    return result


def read_recipe(path):
    recipe = json.loads(limited_read(path, MAX_MANIFEST), object_pairs_hook=unique_fields)
    keys(recipe, ["version", "assets"])
    if (type(recipe.get("version")) is not int or recipe["version"] != 1
            or not isinstance(recipe.get("assets"), list) or not 1 <= len(recipe["assets"]) <= 4096):
        raise ValueError("Expected recipe v1 with 1..4096 assets")
    assets = {}
    for asset in recipe["assets"]:
        keys(asset, ["id", "kind", "source", "settings", "dependencies", "provenance"])
        name = asset.get("id")
        if not valid_id(name) or name in assets:
            raise ValueError(f"Invalid or duplicate ID: {name}")
        if not isinstance(asset.get("source"), str) or not asset["source"]:
            raise ValueError(f"Missing source for {name}")
        settings = asset.get("settings", {})
        if not isinstance(settings, dict):
            raise ValueError(f"Invalid settings for {name}")
        provenance = asset.get("provenance", {})
        keys(provenance, ["provider", "reference"])
        if any(not isinstance(value, str) or not value.strip() or len(value) > 1024
               for value in provenance.values()):
            raise ValueError(f"Expected nonempty provenance strings up to 1024 characters for {name}")
        kind = asset.get("kind")
        arguments = settings_args(kind, settings)
        deps = asset.get("dependencies", [])
        if (not isinstance(deps, list) or len(deps) > 64 or not all(valid_id(d) for d in deps)
                or len(deps) != len(set(deps))):
            raise ValueError(f"Invalid dependencies for {name}")
        source = Path(asset["source"])
        if source.is_absolute() or source.drive:
            raise ValueError(f"Expected recipe-relative source for {name}")
        assets[name] = RecipeAsset(kind, (path.parent / source).resolve(), arguments,
                                   sorted(deps), settings, provenance)

    order = dependency_order({name: asset.dependencies for name, asset in assets.items()})
    return assets, order


def dependency_order(dependencies):
    order = []
    depths = {}
    visiting = set()

    def visit(name):
        if name in depths:
            return depths[name]
        if name not in dependencies or name in visiting or len(visiting) >= 64:
            raise ValueError(f"Unknown, cyclic or too-deep dependency: {name}")
        visiting.add(name)
        depth = 1 + max((visit(d) for d in dependencies[name]), default=0)
        visiting.remove(name)
        if depth > 64:
            raise ValueError(f"Dependency depth exceeds 64: {name}")
        depths[name] = depth
        order.append(name)
        return depth

    for name in sorted(dependencies):
        visit(name)
    return order


def companion_hashes(root, names):
    if not isinstance(names, list) or any(not isinstance(n, str) for n in names):
        raise ValueError("Invalid companion index")
    result = []
    for name in names:
        path = (root / name).resolve()
        if not path.is_relative_to(root):
            raise ValueError(f"Companion outside model directory: {name}")
        result.append([name, digest(limited_read(path, MAX_SOURCE))])
    return result


def content_key(base, companions):
    return digest(canonical([base, companions]))


def lookup(cache, base, source_dir):
    names = get_record(cache / "inputs" / (base + ".json"))
    if names is None:
        return None
    try:
        key = content_key(base, companion_hashes(source_dir, names))
        entry = get_record(cache / "entries" / (key + ".json"))
        if entry is None:
            return None
        sha, size = entry["sha256"], entry["size"]
        if not SHA.fullmatch(sha) or type(size) is not int or not 1 <= size <= MAX_PAYLOAD:
            return None
        data = verified(cache / "objects" / (sha + ".wecook"), sha, size)
        if data is not None:
            return key, sha, data
    except (FileNotFoundError, ValueError, KeyError, TypeError):
        pass
    return None


def build_one(cache, base, source, source_bytes, kind, arguments, cooker):
    with tempfile.TemporaryDirectory(dir=cache, prefix=".build-") as tmp:
        work = Path(tmp)
        # Source digests cover precisely the bytes passed to the native compiler.
        staged_source = work / "source"
        staged_source.write_bytes(source_bytes)
        payload = work / "out"
        companions = work / "companions"
        companions.mkdir()
        cmd = [cooker, kind, staged_source, payload]
        if kind == "mesh":
            cmd.extend([source.parent, companions])
        subprocess.run([*cmd, *arguments], check=True)
        data = limited_read(payload, MAX_PAYLOAD)
        names = sorted(p.relative_to(companions).as_posix() for p in companions.rglob("*") if p.is_file())
        key = content_key(base, companion_hashes(companions, names))
        sha = digest(data)
        put_object(cache, sha, data)
        set_record(cache / "entries" / (key + ".json"), {"sha256": sha, "size": len(data)})
        set_record(cache / "inputs" / (base + ".json"), names)
        return key, sha, data


def cook_package(recipe, cache, output, cooker, target="portable-v1", *, mesh_id=None):
    if target != "portable-v1":
        raise ValueError("Supported target format: portable-v1")
    recipe, cache, output, cooker = (Path(p).resolve() for p in (recipe, cache, output, cooker))
    if output.is_relative_to(cache) or cache.is_relative_to(output):
        raise ValueError("Use separate cache and package directories")
    assets, order = read_recipe(recipe)
    if mesh_id is not None and (mesh_id not in assets or assets[mesh_id].kind != "mesh"):
        raise ValueError(f"No mesh with logical ID {mesh_id!r} in the recipe")
    # The host compiler is statically linked to the format codecs. Hash the builder
    # as well so mapper/recipe changes cannot silently reuse an older result.
    compiler = [COOK_VERSION, digest(cooker.read_bytes()), digest(Path(__file__).read_bytes()), target]
    cache.mkdir(parents=True, exist_ok=True)
    result_keys = {}
    rows = []
    hits = 0
    output_binding = None
    for name in order:
        asset = assets[name]
        kind, source, arguments, deps = asset.kind, asset.source, asset.arguments, asset.dependencies
        source_bytes = limited_read(source, MAX_SOURCE)
        base = digest(canonical([compiler, kind, arguments, digest(source_bytes),
                                 [[d, result_keys[d]] for d in deps]]))
        cached = lookup(cache, base, source.parent)
        if cached is None:
            key, sha, payload = build_one(cache, base, source, source_bytes, kind, arguments, cooker)
        else:
            key, sha, payload = cached
            hits += 1
        result_keys[name] = key
        put_object(output, sha, payload)
        rows.append("\t".join([name, kind, sha, str(len(payload)), *deps]))
        if name == mesh_id:
            output_binding = CookedOutput(asset.settings, asset.provenance,
                                          output / "objects" / (sha + ".wecook"), sha, len(payload))

    manifest = ("WECOOK\t1\n" + "\n".join(sorted(rows)) + "\n").encode("ascii")
    if len(manifest) > MAX_MANIFEST:
        raise ValueError("Manifest exceeds 4 MiB")
    # The manifest is the sole release pointer. An older manifest and its objects
    # remain readable throughout a failed, interrupted or overlapping build.
    publish(output / "manifest.wecook", manifest)
    return hits, len(order) - hits, output_binding


def cook(recipe, cache, output, cooker, target="portable-v1"):
    hits, builds, _ = cook_package(recipe, cache, output, cooker, target)
    return hits, builds


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("recipe", "cache", "output", "cooker"):
        parser.add_argument("--" + name, type=Path, required=True)
    parser.add_argument("--target", default="portable-v1")
    try:
        hits, builds = cook(**vars(parser.parse_args()))
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        sys.exit(f"cook_assets: {error}")
    print(f"Cooked {builds}; cache hits {hits}")


if __name__ == "__main__":
    main()
