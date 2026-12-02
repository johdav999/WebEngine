"""Inspect and apply offline edits to WebEngine scene archives."""

import argparse
import hashlib
import json
import math
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile


MAX_PATCH_BYTES = 16 << 20
MAX_OPERATIONS = 4096
MAX_SCENE_BYTES = 512 << 20
SAVED_ID = re.compile(r"[a-zA-Z0-9_.:\-]{1,128}", re.ASCII)
ASSET_ID = re.compile(r"[A-Za-z0-9_./-]{1,1024}", re.ASCII)
TRANSFORM_FIELDS = ("position", "rotation", "scale")
COLLISION_POLICIES = ("none", "static-mesh")


def exact_fields(obj, required, allowed):
    if not isinstance(obj, dict):
        raise ValueError("Expected a JSON object")
    missing = set(required) - obj.keys()
    unknown = obj.keys() - set(allowed)
    if missing or unknown:
        raise ValueError(f"Missing fields {sorted(missing)}, unknown fields {sorted(unknown)}")


def unique_fields(pairs):
    result = {}
    for key, value in pairs:
        if key in result:
            raise ValueError(f"Duplicate JSON field {key!r}")
        result[key] = value
    return result


def invalid_constant(value):
    raise ValueError(f"Nonfinite JSON number {value!r}")


def text(value, field, limit=512):
    if (not isinstance(value, str) or not value or "\0" in value or
            len(value.encode("utf-8")) > limit):
        raise ValueError(f"{field} must contain 1 to {limit} UTF-8 bytes")
    return value


def saved_id(value, field="id"):
    if not isinstance(value, str) or not SAVED_ID.fullmatch(value):
        raise ValueError(f"{field} is not a valid saved node ID")
    return value


def asset_id(value):
    if (not isinstance(value, str) or not ASSET_ID.fullmatch(value) or
            any(segment in ("", ".", "..") for segment in value.split("/"))):
        raise ValueError("asset is not a valid cooker logical ID")
    return value


def number(value):
    if type(value) not in (int, float) or not math.isfinite(float(value)):
        raise ValueError("Expected a finite JSON number")
    return repr(float(value))


def vector(value):
    if not isinstance(value, list) or len(value) != 3:
        raise ValueError("Expected an array of three numbers")
    return ",".join(number(item) for item in value)


def filename(value, base):
    return str((base / text(value, "file path", limit=4096)).resolve(strict=True))


def collision(operation, default):
    if "collision" not in operation:
        return default
    value = operation["collision"]
    if value not in COLLISION_POLICIES:
        raise ValueError("collision must be 'none' or 'static-mesh'")
    return value


def operation_fields(operation, base):
    common = ("op", "id")
    if not isinstance(operation, dict):
        raise ValueError("Expected an operation object")
    command = operation.get("op")
    target = asset_id(operation.get("asset")) if command == "rebind_asset" else saved_id(operation.get("id"))
    if command in ("add_actor", "place_mesh", "place_prefab"):
        extras = {
            "add_actor": (),
            "place_mesh": ("mesh", "collision", "asset"),
            "place_prefab": ("prefab",),
        }[command]
        required = (*common, *(field for field in extras if field in ("mesh", "prefab")))
        exact_fields(operation, required, (*common, "parent", "name", *TRANSFORM_FIELDS, *extras))
        parent = saved_id(operation["parent"], "parent") if "parent" in operation else ""
        name = text(operation["name"], "name") if "name" in operation else ""
        fields = [target, parent, name]
        fields.extend(vector(operation[key]) if key in operation else "" for key in TRANSFORM_FIELDS)
        if command == "place_mesh":
            asset = asset_id(operation["asset"]) if "asset" in operation else ""
            fields.extend((filename(operation["mesh"], base), collision(operation, "none"), asset))
        elif command == "place_prefab":
            fields.append(filename(operation["prefab"], base))
    elif command == "set_transform":
        exact_fields(operation, common, (*common, *TRANSFORM_FIELDS))
        if not any(field in operation for field in TRANSFORM_FIELDS):
            raise ValueError("Expected at least one transform field")
        fields = [target, *(vector(operation[key]) if key in operation else "" for key in TRANSFORM_FIELDS)]
    elif command == "set_property":
        keys = (*common, "key", "value")
        exact_fields(operation, keys, keys)
        value = operation["value"]
        if type(value) is bool:
            type_name, encoded = "boolean", "true" if value else "false"
        elif isinstance(value, str):
            type_name, encoded = "text", text(value, "value")
        else:
            type_name, encoded = "number", number(value)
        fields = [target, text(operation["key"], "key"), type_name, encoded]
    elif command == "reparent":
        required = (*common, "parent")
        exact_fields(operation, required, (*required, "keep"))
        keep = operation.get("keep", "world")
        if keep not in ("world", "local"):
            raise ValueError("keep must be 'world' or 'local'")
        fields = [target, saved_id(operation["parent"], "parent"), keep]
    elif command in ("rebind_mesh", "rebind_asset"):
        required = (*common, "mesh") if command == "rebind_mesh" else ("op", "asset", "mesh")
        exact_fields(operation, required, (*required, "collision"))
        fields = [target, filename(operation["mesh"], base), collision(operation, "")]
    else:
        raise ValueError(f"Unknown scene operation {command!r}")
    return "\t".join([command, *(field.encode("utf-8").hex() for field in fields)])


def compile_patch(source):
    with source.open("rb") as file:
        payload = file.read(MAX_PATCH_BYTES + 1)
    if len(payload) > MAX_PATCH_BYTES:
        raise ValueError("Patch input exceeds the size limit")
    patch = json.loads(payload, object_pairs_hook=unique_fields, parse_constant=invalid_constant)
    keys = ("version", "operations")
    exact_fields(patch, keys, keys)
    if type(patch["version"]) is not int or patch["version"] != 1:
        raise ValueError("Expected patch version 1")
    operations = patch["operations"]
    if not isinstance(operations, list) or not 1 <= len(operations) <= MAX_OPERATIONS:
        raise ValueError(f"Expected 1 to {MAX_OPERATIONS} operations")
    records = []
    for index, operation in enumerate(operations, start=1):
        try:
            records.append(operation_fields(operation, source.parent))
        except (ValueError, OSError, OverflowError, UnicodeError) as error:
            raise ValueError(f"Operation {index}: {error}") from error
    protocol = ("\n".join(records) + "\n").encode("ascii")
    if len(protocol) > MAX_PATCH_BYTES:
        raise ValueError("Expanded patch exceeds the size limit")
    return protocol


def invoke(tool, *args):
    process = subprocess.run([str(tool), *map(str, args)], capture_output=True, check=False)
    if process.returncode:
        error = process.stderr.decode("utf-8", errors="replace").strip()
        raise ValueError(error or f"Scene backend returned exit code {process.returncode}")
    return json.loads(process.stdout)


def sha256(source, copy=None):
    digest = hashlib.sha256()
    total = 0
    with source.open("rb") as file:
        while chunk := file.read(1 << 20):
            total += len(chunk)
            if total > MAX_SCENE_BYTES:
                raise ValueError("Scene exceeds the archive size limit")
            digest.update(chunk)
            if copy:
                copy.write(chunk)
    return digest.hexdigest()


def output_path(value, suffix):
    output = value.absolute()
    if output.suffix.lower() != suffix:
        raise ValueError(f"Output filename must end with {suffix}")
    if output.exists() or output.is_symlink():
        raise FileExistsError(f"Output already exists: {output}")
    return output


def publish(staged, output):
    # Windows rename and POSIX link both reject existing destinations atomically.
    if os.name == "nt":
        staged.rename(output)
    else:
        os.link(staged, output)


def execute(args):
    if args.command == "inspect":
        focus = [saved_id(args.id)] if args.id else []
        return invoke(args.tool, "inspect", args.input, *focus)
    if args.command == "validate":
        return invoke(args.tool, "validate", args.input)
    suffix = ".weprefab" if args.command == "capture-prefab" else ".wescene"
    output = output_path(args.output, suffix) if args.output else None
    location = output.parent if output else None
    with tempfile.TemporaryDirectory(dir=location, prefix=".we-scene-") as workspace:
        workspace = Path(workspace)
        staged = workspace / f"staged{suffix}"
        if args.command == "new":
            result = invoke(args.tool, "new", staged)
        elif args.command == "capture-prefab":
            result = invoke(args.tool, "capture-prefab", args.input, saved_id(args.id), staged)
        else:
            patch = workspace / "patch"
            patch.write_bytes(compile_patch(args.patch.resolve(strict=True)))
            source = workspace / "source.wescene"
            with source.open("wb") as copy:
                source_hash = sha256(args.input, copy)
            if args.expect_source and source_hash != args.expect_source.lower():
                raise ValueError("Input archive changed since the reviewed patch")
            result = invoke(args.tool, "apply", source, patch, staged)
            if sha256(args.input) != source_hash:
                raise ValueError("Input archive changed during the operation")
            result_hash = sha256(staged)
            if args.expect_result and result_hash != args.expect_result.lower():
                raise ValueError("Candidate archive changed since the reviewed patch")
            result.update({"sourceSha256": source_hash, "resultSha256": result_hash,
                           "dryRun": output is None})
        if output:
            publish(staged, output)
            result["output"] = str(output)
        return result


def parse_args():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--tool", type=Path, help="Path to the native scene_tool executable")
    commands = parser.add_subparsers(dest="command", required=True)
    new = commands.add_parser("new", help="Create a starter scene with ground and cameras")
    new.add_argument("output", type=Path)
    inspect = commands.add_parser("inspect", help="Print saved IDs, hierarchy and typed properties")
    inspect.add_argument("input", type=Path)
    inspect.add_argument("--id", help="Include typed properties for one saved node")
    validate = commands.add_parser("validate", help="Load and validate an archive")
    validate.add_argument("input", type=Path)
    capture = commands.add_parser("capture-prefab", help="Capture an actor as a reusable prefab")
    capture.add_argument("input", type=Path)
    capture.add_argument("id")
    capture.add_argument("output", type=Path)
    apply = commands.add_parser("apply", help="Validate a patch and optionally publish a new archive")
    apply.add_argument("input", type=Path)
    apply.add_argument("patch", type=Path)
    apply.add_argument("--output", type=Path, help="New .wescene path. Omit for a dry run.")
    apply.add_argument("--expect-source", help="Require the SHA-256 returned by a prior dry run")
    apply.add_argument("--expect-result", help="Require the candidate SHA-256 returned by a prior dry run")
    args = parser.parse_args()
    if args.tool is None:
        found = shutil.which("scene_tool")
        if not found:
            parser.error("Pass --tool or put the native scene_tool executable on PATH.")
        args.tool = Path(found)
    args.tool = args.tool.absolute()
    for field in ("expect_source", "expect_result"):
        value = getattr(args, field, None)
        if value and not re.fullmatch(r"[0-9a-fA-F]{64}", value):
            parser.error(f"--{field.replace('_', '-')} requires a 64-digit SHA-256.")
    return args


def main():
    try:
        print(json.dumps(execute(parse_args()), allow_nan=False))
    except (ValueError, OSError, OverflowError, RecursionError) as error:
        print(f"scene tool: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
