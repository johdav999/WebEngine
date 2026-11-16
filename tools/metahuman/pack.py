"""Pack an explicit MetaHuman manifest and its referenced files into .wemh.

No Unreal extraction, implicit material guessing, or groom-to-card conversion.
Run: python tools/metahuman/pack.py character.json character.wemh
"""
import argparse
import json
import os
from pathlib import Path
import struct
import tempfile


def pack(manifest_path: Path, output: Path):
    root = manifest_path.resolve().parent
    def unique(pairs):
        result = {}
        for key, value in pairs:
            if key in result:
                raise ValueError(f"Duplicate manifest key: {key}")
            result[key] = value
        return result
    manifest = json.loads(manifest_path.read_text(encoding="utf-8"), object_pairs_hook=unique,
                          parse_constant=lambda value: (_ for _ in ()).throw(ValueError(value)))
    if manifest.get("version") != 1:
        raise ValueError("Expected manifest version 1")
    paths = {manifest["dna"]}
    for material in manifest.get("materials", []):
        paths.update(material[key] for key in ("baseColorTexture", "normalTexture", "metallicRoughnessTexture", "occlusionTexture") if key in material)
    for hair in manifest.get("hair", []):
        paths.update((hair["glb"], hair["bindings"]))
    for strands in manifest.get("strands", []):
        paths.update((strands["curves"], strands["bindings"]))
    if not 1 <= len(paths) <= 128:
        raise ValueError("Package requires 1..128 files")
    encoded = json.dumps(manifest, ensure_ascii=False, allow_nan=False, separators=(",", ":")).encode()
    if len(encoded) > 4 * 1024 * 1024:
        raise ValueError("Manifest exceeds 4 MiB")
    members = []
    total = 16 + len(encoded)
    for name in sorted(paths):
        if not isinstance(name, str) or not name or ".." in name or "\\" in name or ":" in name or name.startswith("/"):
            raise ValueError(f"Invalid member path: {name!r}")
        path = (root / name).resolve()
        if not path.is_relative_to(root):
            raise ValueError("Member resolves outside manifest directory")
        if path == output.resolve():
            raise ValueError("Output must not replace an input")
        label = name.encode()
        size = path.stat().st_size
        if not 1 <= len(label) <= 256 or not 1 <= size <= 256 * 1024 * 1024:
            raise ValueError(f"Member exceeds limits: {name}")
        total += 8 + len(label) + size
        if total > 512 * 1024 * 1024:
            raise ValueError("Package exceeds 512 MiB")
        members.append((label, path.read_bytes()))
    output.parent.mkdir(parents=True, exist_ok=True)
    temporary = None
    try:
        with tempfile.NamedTemporaryFile(dir=output.parent, delete=False) as f:
            temporary = Path(f.name)
            f.write(b"WEMH0001" + struct.pack("<II", len(encoded), len(members)) + encoded)
            for label, data in members:
                f.write(struct.pack("<II", len(label), len(data)) + label + data)
        os.replace(temporary, output)
    finally:
        if temporary and temporary.exists():
            temporary.unlink()
    return total


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("manifest", type=Path)
    p.add_argument("output", type=Path)
    a = p.parse_args()
    print(f"Packed {pack(a.manifest, a.output)} bytes into {a.output}")
