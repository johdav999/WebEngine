"""Download the pinned Windows CUDA worker and TRELLIS.2 GGUF weights."""

import argparse
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import sys
import zipfile


RUNTIME = "v0.8.1"
MODEL = "a57397bd3d351599d9729fc144b3f87c3f87d65b"
ARCHIVE = "trellis-cuda12-windows-x64.zip"
ARCHIVE_HASH = "8b948b62fc857cab0e064d0962b9f7961a246620bddabbc8a0c00521db78dfb5"
WEIGHTS = {
    "birefnet.gguf": "10c5dd4dcac904cf81c9a16180eb66f167dd52ab55867f54a44567b0b2babbc1",
    "dinov3.gguf": "6473cf96fd275bf84f5cc0556975a2abaa10b641e4a07101dcad561df1917ef2",
    "shape_dec.gguf": "79a52ddfed3454f724683940c11cfbfcf76c427ab3b7fdeb4c3cfc6d26647de4",
    "shape_flow_1024.gguf": "54e49e3408b9f77bdc85c3f5a400a58a1d9fc091e111986eda7caeaea621b305",
    "shape_flow_512.gguf": "de7b87a92280035258c94314258e3b8314de39e5f001eac1ada0b4087785fb63",
    "ss_dec.gguf": "2790b5eecb261cc877d9bf175ce2bd6dd48cd65be8c042c5f5bc023dfca01cf7",
    "ss_flow.gguf": "a43c6393ee4a763a03e382de750d4f62752bacf969940442fd856230e62b88c2",
    "tex_dec.gguf": "20b208e402db907c6800dd4ad486a0d6e927e4511a6ff87fb51049794988927b",
    "tex_flow_1024.gguf": "028d3be82075f8a4d8b4bd08985e1215ac3783ed332dbf7e8fd6535fcdd3d5a8",
    "tex_flow_512.gguf": "fff7bca6418ad607b8b9ff24034ff63f591d0a9b72f308960bffd6f5cd17390b",
}


def sha256(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def download(curl, url, target, digest):
    if target.exists():
        if sha256(target) != digest:
            raise ValueError(f"Checksum mismatch for {target}. Move it aside and retry.")
        return target
    partial = target.with_suffix(target.suffix + ".partial")
    # A prior run may have completed the transfer before it was interrupted.
    if not partial.exists() or sha256(partial) != digest:
        print(f"Downloading {target.name}", file=sys.stderr, flush=True)
        command = [curl, "--fail", "--silent", "--show-error", "--location",
                   "--proto", "=https", "--proto-redir", "=https", "--retry", "2",
                   "--connect-timeout", "30", "--speed-limit", "1024", "--speed-time", "90",
                   "--continue-at", "-", "--output", str(partial), url]
        subprocess.run(command, check=True)
    if sha256(partial) != digest:
        raise ValueError(f"Checksum mismatch for {partial}. Move it aside and retry.")
    partial.replace(target)
    return target


def install(root, cascade):
    curl = shutil.which("curl.exe")
    if not curl:
        raise ValueError("curl.exe is needed to download the pinned files.")
    root.mkdir(parents=True, exist_ok=True)
    lock = root / ".setup.lock"
    lock.touch(exist_ok=False)
    try:
        models = root / f"models-q4-{MODEL[:7]}"
        runtime = root / f"runtime-{RUNTIME}-cuda12"
        models.mkdir(exist_ok=True)
        runtime.mkdir(exist_ok=True)
        release = f"https://github.com/pwilkin/trellis.cpp/releases/download/{RUNTIME}"
        model = f"https://huggingface.co/ilintar/trellis2-gguf/resolve/{MODEL}/q4"
        with ThreadPoolExecutor(max_workers=4) as pool:
            archive = pool.submit(download, curl, f"{release}/{ARCHIVE}", root / ARCHIVE,
                                  ARCHIVE_HASH)
            weights = [pool.submit(download, curl, f"{model}/{name}", models / name, digest)
                       for name, digest in WEIGHTS.items() if cascade or "1024" not in name]
            with zipfile.ZipFile(archive.result()) as bundle:
                for member in bundle.infolist():
                    if not (runtime / member.filename).resolve().is_relative_to(runtime):
                        raise ValueError(f"Unsafe archive path: {member.filename}")
                bundle.extractall(runtime)
            executables = list(runtime.rglob("trellis-cli.exe"))
            if len(executables) != 1:
                raise ValueError("Expected one trellis-cli.exe in the pinned archive.")
            for weight in weights:
                weight.result()
        config = {"exe": str(executables[0]), "models": str(models),
                  "runtime_revision": RUNTIME, "model_revision": f"{MODEL}:q4",
                  "cascade": all((models / name).is_file() for name in WEIGHTS)}
        config_path = root / "setup.json"
        if config_path.is_file():
            try:
                existing = json.loads(config_path.read_text(encoding="utf-8-sig"))
            except (UnicodeDecodeError, json.JSONDecodeError):
                existing = {}
            if isinstance(existing, dict):
                for key in ("multiview_exe", "multiview_runtime_revision"):
                    if isinstance(existing.get(key), str) and existing[key]:
                        config[key] = existing[key]
        pending_config = root / "setup.json.partial"
        pending_config.write_text(json.dumps(config, indent=2) + "\n", encoding="utf-8")
        pending_config.replace(config_path)
        return config
    finally:
        lock.unlink()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", required=True, type=Path, help="Cache on a drive with at least 10 GB free")
    parser.add_argument("--cascade", action="store_true", help="Also download the 1024 flow weights")
    args = parser.parse_args()
    try:
        print(json.dumps(install(args.root.resolve(), args.cascade), indent=2))
    except (OSError, ValueError, subprocess.CalledProcessError, zipfile.BadZipFile) as error:
        print(f"Trellis setup failed: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
