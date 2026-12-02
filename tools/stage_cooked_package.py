"""Stage exactly one published WebEngine package into a new release directory."""

import argparse
import hashlib
import re
import tempfile
from pathlib import Path

from cook_assets import MAX_MANIFEST, MAX_PAYLOAD, SHA, dependency_order, limited_read, valid_id


def stage_package(source: Path, destination: Path) -> None:
    # Keep one manifest snapshot for the complete copy. Concurrent cooks can
    # publish a newer manifest while these immutable objects are being staged.
    manifest = limited_read(source / "manifest.wecook", MAX_MANIFEST)
    rows = manifest.decode("ascii").removesuffix("\n").split("\n")
    if not 2 <= len(rows) <= 4097 or rows[0] != "WECOOK\t1":
        raise ValueError("Invalid cooked release manifest")
    objects = {}
    dependencies = {}
    for row in rows[1:]:
        fields = row.split("\t")
        if not 4 <= len(fields) <= 68 or not SHA.fullmatch(fields[2]):
            raise ValueError("Invalid cooked object digest")
        name, kind, digest, length, *prerequisites = fields
        if not valid_id(name) or name in dependencies or kind not in ("mesh", "texture", "terrain"):
            raise ValueError("Invalid cooked release entry")
        if not all(valid_id(dep) for dep in prerequisites) or len(set(prerequisites)) != len(prerequisites):
            raise ValueError("Invalid cooked release dependencies")
        dependencies[name] = prerequisites
        if not re.fullmatch(r"[1-9][0-9]{0,8}", length):
            raise ValueError("Invalid cooked object size")
        size = int(length)
        if size > MAX_PAYLOAD or objects.setdefault(digest, (kind, size)) != (kind, size):
            raise ValueError("Invalid or conflicting cooked object metadata")
    dependency_order(dependencies)
    if destination.exists():
        raise FileExistsError(f"Release destination already exists: {destination}")
    destination.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=destination.parent) as temporary:
        stage = Path(temporary) / "package"
        (stage / "objects").mkdir(parents=True)
        for digest, (_, size) in objects.items():
            relative = Path("objects", digest + ".wecook")
            checksum = hashlib.sha256()
            with (source / relative).open("rb") as src, (stage / relative).open("xb") as dst:
                remaining = size
                while remaining:
                    block = src.read(min(remaining, 1024 * 1024))
                    if not block:
                        raise ValueError(f"Truncated cooked object {digest}")
                    dst.write(block)
                    checksum.update(block)
                    remaining -= len(block)
                if src.read(1) or checksum.hexdigest() != digest:
                    raise ValueError(f"Invalid cooked object {digest}")
        (stage / "manifest.wecook").write_bytes(manifest)
        stage.rename(destination)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("destination", type=Path)
    arguments = parser.parse_args()
    stage_package(arguments.source, arguments.destination)
