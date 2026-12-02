"""Run TRELLIS image-to-GLB authoring jobs on the local machine."""

from __future__ import annotations

import argparse
import contextlib
import datetime as dt
import errno
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time
import uuid
from pathlib import Path

import glb
from worker import run_worker


ROOT = Path(__file__).resolve().parents[2]
MAX_REFERENCE_BYTES = 32 * 1024 * 1024
MAX_REFERENCE_EDGE = 8192
MAX_VIEWS = 8
WEIGHTS = (
    "dinov3.gguf", "ss_flow.gguf", "ss_dec.gguf", "shape_flow_512.gguf",
    "shape_dec.gguf", "tex_flow_512.gguf", "tex_dec.gguf",
)
CASCADE_WEIGHTS = ("shape_flow_1024.gguf", "tex_flow_1024.gguf")
JOB_ID = re.compile(r"[0-9a-f]{32}")
NAME = re.compile(r"[a-z0-9][a-z0-9_-]{0,63}")


def utc_now() -> str:
    return dt.datetime.now(dt.timezone.utc).isoformat(timespec="seconds")


def sha256(path: Path) -> str:
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


@contextlib.contextmanager
def try_lock(path: Path):
    """An OS lock on byte zero releases if the owning process exits."""
    mode = "r+b" if path.exists() else "a+b"
    with path.open(mode) as stream:
        # Windows allows locking byte zero on an empty file. Keeping the file
        # in place avoids a second owner opening a different file at the same path.
        if os.name == "nt":
            import msvcrt

            try:
                msvcrt.locking(stream.fileno(), msvcrt.LK_NBLCK, 1)
            except OSError as exc:
                if exc.errno not in (errno.EACCES, errno.EAGAIN):
                    raise
                yield False
            else:
                try:
                    yield True
                finally:
                    msvcrt.locking(stream.fileno(), msvcrt.LK_UNLCK, 1)
        else:
            import fcntl

            try:
                fcntl.flock(stream.fileno(), fcntl.LOCK_EX | fcntl.LOCK_NB)
            except BlockingIOError:
                yield False
            else:
                try:
                    yield True
                finally:
                    fcntl.flock(stream.fileno(), fcntl.LOCK_UN)


@contextlib.contextmanager
def state_lock(job: Path):
    deadline = time.monotonic() + 5
    while True:
        with try_lock(job / ".state.lock") as acquired:
            if acquired:
                yield
                return
        if time.monotonic() >= deadline:
            raise ValueError("job state is busy; retry")
        time.sleep(0.025)


def write_manifest(job: Path, record: dict) -> None:
    temporary = job / "manifest.tmp"
    with temporary.open("w", encoding="utf-8", newline="\n") as stream:
        json.dump(record, stream, indent=2, allow_nan=False)
        stream.write("\n")
        stream.flush()
        os.fsync(stream.fileno())
    temporary.replace(job / "manifest.json")


def read_record(job: Path) -> dict:
    record = json.loads((job / "manifest.json").read_text(encoding="utf-8"))
    if not isinstance(record, dict) or record.get("schema") != 1 or record.get("job_id") != job.name:
        raise ValueError("invalid job manifest")
    if record["state"] == "running":
        with try_lock(job / ".owner.lock") as available:
            if available:
                record["state"] = "interrupted"
            elif (job / ".cancel").is_file():
                record["state"] = "cancel_requested"
    return {"directory": str(job), **record}


def job_path(root: Path, job_id: str) -> Path:
    if not JOB_ID.fullmatch(job_id):
        raise ValueError("invalid job ID")
    path = root / job_id
    if path.resolve() != path or not (path / "manifest.json").is_file():
        raise ValueError(f"job does not exist: {job_id}")
    return path


def status(root: Path, args: argparse.Namespace) -> dict:
    if not args.job:
        jobs = []
        if root.is_dir():
            for job in root.iterdir():
                if JOB_ID.fullmatch(job.name) and job.resolve() == job and (job / "manifest.json").is_file():
                    with state_lock(job):
                        record = read_record(job)
                    jobs.append({field: record[field] for field in ("job_id", "name", "state", "started_at", "directory")})
        return {"jobs": sorted(jobs, key=lambda entry: entry["started_at"], reverse=True)}
    job = job_path(root, args.job)
    with state_lock(job):
        record = read_record(job)
    path = job / "worker.log"
    if path.is_file():
        with path.open("rb") as stream:
            stream.seek(max(0, stream.seek(0, os.SEEK_END) - 4096))
            record["log_tail"] = stream.read(4096).decode("utf-8", errors="replace").splitlines()[-10:]
    return record


def cancel(root: Path, args: argparse.Namespace) -> dict:
    job = job_path(root, args.job)
    with state_lock(job):
        record = read_record(job)
        if record["state"] == "running":
            (job / ".cancel").touch(exist_ok=True)
            record["state"] = "cancel_requested"
    return {"job_id": args.job, "state": record["state"]}


def paths(args: argparse.Namespace, multi_image: bool = False) -> tuple[Path, Path]:
    if args.config:
        config_path = Path(args.config).expanduser().resolve(strict=True)
        config = json.loads(config_path.read_text(encoding="utf-8-sig"))
        if not isinstance(config, dict):
            raise ValueError("expected a TRELLIS configuration object")
        configured_multiview = multi_image and not args.exe and config.get("multiview_exe") is not None
        explicit_multiview_exe = multi_image and bool(args.exe)
        for field in ("exe", "models", "runtime_revision", "model_revision"):
            if field == "runtime_revision" and explicit_multiview_exe:
                continue
            key = f"multiview_{field}" if configured_multiview and field in ("exe", "runtime_revision") else field
            if getattr(args, field, None) is None and config.get(key) is not None:
                value = config[key]
                if not isinstance(value, str) or not value:
                    raise ValueError(f"invalid configuration value: {key}")
                if field in ("exe", "models"):
                    value = str(config_path.parent / value)
                setattr(args, field, value)
    if args.exe:
        exe = Path(args.exe).expanduser().resolve()
    else:
        found = shutil.which("trellis-cli")
        if found is None:
            raise ValueError("trellis-cli not found; set --exe or TRELLIS_EXE")
        exe = Path(found).resolve()
    if not exe.is_file() or (os.name == "nt" and exe.suffix.lower() != ".exe"):
        raise ValueError(f"trellis executable not found: {exe}")
    if not args.models:
        raise ValueError("set --models or TRELLIS_MODELS to the GGUF directory")
    models = Path(args.models).expanduser().resolve()
    if not models.is_dir():
        raise ValueError(f"GGUF directory not found: {models}")
    return exe, models


def model_inventory(models: Path, resolution: int, background: str) -> list[dict]:
    names = list(WEIGHTS)
    if resolution > 512:
        names.extend(CASCADE_WEIGHTS)
    if background == "birefnet" or background == "auto" and (models / "birefnet.gguf").exists():
        names.append("birefnet.gguf")
    inventory, invalid = [], []
    for name in names:
        path = models / name
        if path.is_file():
            with path.open("rb") as stream:
                header = stream.read(4)
            if header == b"GGUF" and path.stat().st_size >= 24:
                inventory.append({"file": name, "bytes": path.stat().st_size})
                continue
        invalid.append(name)
    if invalid:
        raise ValueError("missing or invalid GGUF files: " + ", ".join(invalid))
    return inventory


def gpu_snapshot() -> list[str]:
    nvidia_smi = shutil.which("nvidia-smi")
    if nvidia_smi is None:
        return []
    try:
        result = subprocess.run(
            [nvidia_smi, "--query-gpu=index,name,memory.total,memory.free,driver_version", "--format=csv,noheader"],
            capture_output=True, encoding="utf-8", errors="replace", timeout=5, check=False,
        )
    except (OSError, subprocess.TimeoutExpired):
        return []
    return result.stdout.splitlines() if result.returncode == 0 else []


def worker_options(exe: Path) -> set[str]:
    result = subprocess.run(
        [str(exe), "--help"], cwd=exe.parent, capture_output=True, encoding="utf-8",
        errors="replace", timeout=15, check=False,
    )
    help_text = result.stdout + result.stderr
    required = ("--models", "--seed", "--steps", "--res", "--atlas", "--gpu", "--webp", "--require-gpu", "--bg-removal")
    options = set(re.findall(r"(?<![\w-])--[a-z][a-z0-9-]*\b", help_text))
    if result.returncode != 0 or not options.issuperset(required):
        raise ValueError(f"trellis-cli is not runnable or lacks required options: {help_text[-500:]}")
    return options


def require_multi_image(exe: Path, options: set[str]) -> None:
    if not {"--trellis2-mv", "--trellis2-mv-mode", "--output"}.issubset(options):
        raise ValueError(f"TRELLIS.2 pose-free multi-image mode is unavailable in {exe}. "
                         "Set multiview_exe in the configuration or pass a compatible --exe.")


def default_face_cap(face_target_supported: bool, resolution: int) -> int:
    if face_target_supported:
        return 25_000
    # v0.8.1 has fixed 150k/300k QEM targets. Hole filling can add triangles
    # after simplification, so leave room while enforcing a finite GLB budget.
    return 165_000 if resolution == 512 else 330_000


def doctor(root: Path, args: argparse.Namespace) -> dict:
    exe, models = paths(args, args.multi_image)
    options = worker_options(exe)
    if args.multi_image:
        require_multi_image(exe, options)
    face_target_supported = "--faces" in options
    return {
        "state": "configured",
        "jobs_root": str(root),
        "executable": str(exe),
        "multi_image": args.multi_image,
        "models": str(models),
        "face_target_supported": face_target_supported,
        "default_face_cap": default_face_cap(face_target_supported, args.resolution),
        "weights": model_inventory(models, args.resolution, args.background),
        "nvidia_smi": gpu_snapshot(),
    }


def reference_image(path: Path) -> tuple[str, bytes, tuple[int, int]]:
    with path.open("rb") as stream:
        data = stream.read(MAX_REFERENCE_BYTES + 1)
    if len(data) > MAX_REFERENCE_BYTES:
        raise ValueError("reference exceeds 32 MiB")
    if data.startswith(glb.PNG):
        suffix, mime = ".png", "image/png"
    elif data.startswith(glb.JPEG):
        suffix, mime = ".jpg", "image/jpeg"
    else:
        raise ValueError("reference must be a PNG or JPEG")
    dimensions = glb.image_size(data, mime)
    if not all(0 < dimension <= MAX_REFERENCE_EDGE for dimension in dimensions):
        raise ValueError("reference dimensions must be at most 8192 pixels per edge")
    return suffix, data, dimensions


def worker_command(exe: Path, job: Path, reference: str, models: Path, settings: dict) -> list[str]:
    candidate = str(job / "candidate.glb")
    if "fusion" in settings:
        inputs = ["--trellis2-mv", str(job / "views"), "--trellis2-mv-mode", settings["fusion"],
                  "--output", candidate]
    else:
        inputs = [str(job / reference), candidate]
    command = [
        str(exe), *inputs,
        "--models", str(models), "--res", str(settings["resolution"]), "--seed", str(settings["seed"]),
        "--atlas", str(settings["atlas"]), "--steps", str(settings["steps"]),
        "--gpu", str(settings["gpu"]), "--require-gpu", "--webp", "off",
    ]
    if settings["face_target_supported"]:
        command.extend(["--faces", str(settings["faces"])])
    if settings["background"] != "auto":
        command.extend(["--bg-removal", settings["background"]])
    return command


def generate(root: Path, args: argparse.Namespace) -> dict:
    if not NAME.fullmatch(args.name):
        raise ValueError("name must use lowercase letters, digits, dashes or underscores (1–64 characters)")
    if len(args.image) > MAX_VIEWS:
        raise ValueError(f"multi-image jobs take at most {MAX_VIEWS} references")
    multi_image = len(args.image) > 1
    if not multi_image and args.fusion is not None:
        raise ValueError("--fusion requires at least two --image arguments")
    fusion = args.fusion or "stochastic"
    if multi_image and fusion == "stochastic" and args.steps < len(args.image):
        raise ValueError("stochastic fusion needs at least one sampler step per reference image")
    exe, models = paths(args, multi_image)
    weights = model_inventory(models, args.resolution, args.background)
    options = worker_options(exe)
    if multi_image:
        require_multi_image(exe, options)
    face_target_supported = "--faces" in options
    references, payloads = [], []
    for index, filename in enumerate(args.image, start=1):
        image = Path(filename).expanduser().resolve(strict=True)
        suffix, data, dimensions = reference_image(image)
        reference = f"views/{index:02d}{suffix}" if multi_image else f"reference{suffix}"
        references.append({"file": reference, "source": str(image), "sha256": hashlib.sha256(data).hexdigest(),
                           "width": dimensions[0], "height": dimensions[1]})
        payloads.append(data)
    settings = {key: getattr(args, key) for key in
                ("seed", "resolution", "faces", "atlas", "steps", "gpu", "background", "timeout", "standalone")}
    settings["face_target_supported"] = face_target_supported
    if multi_image:
        settings["fusion"] = fusion
    if settings["faces"] is None:
        settings["faces"] = default_face_cap(face_target_supported, settings["resolution"])

    root.mkdir(parents=True, exist_ok=True)
    with try_lock(root / ".gpu.lock") as available:
        if not available:
            raise ValueError("another TRELLIS job is running in this job store; see status")
        job = root / uuid.uuid4().hex
        job.mkdir()
        with try_lock(job / ".owner.lock") as owner:
            assert owner
            if multi_image:
                (job / "views").mkdir()
            for reference, data in zip(references, payloads):
                (job / reference["file"]).write_bytes(data)
            record = {
                "schema": 1,
                "job_id": job.name,
                "name": args.name,
                "state": "running",
                "started_at": utc_now(),
                "reference": references[0],
                "backend": {
                    "name": "trellis.cpp", "executable": str(exe), "executable_sha256": sha256(exe),
                    "runtime_revision": args.runtime_revision or None,
                    "models": str(models), "model_revision": args.model_revision or None, "weights": weights,
                },
                "settings": settings,
                "log": "worker.log",
            }
            if multi_image:
                record["references"] = references
            with state_lock(job):
                write_manifest(job, record)
            print(f"TRELLIS job {job.name}", file=sys.stderr, flush=True)
            return execute(exe, models, job, record)


def execute(exe: Path, models: Path, job: Path, record: dict) -> dict:
    started = time.monotonic()
    candidate = job / "candidate.glb"
    request = job / ".cancel"
    state, detail, result = "failed", None, None
    settings = record["settings"]
    try:
        command = worker_command(exe, job, record["reference"]["file"], models, settings)
        if request.exists():
            state = "cancelled"
        else:
            state, detail = run_worker(command, exe.parent, job / "worker.log", request, settings["timeout"])
        if state == "succeeded":
            result = glb.inspect(candidate, face_limit=settings["faces"], atlas_limit=settings["atlas"],
                                 standalone=settings["standalone"])
            result.update({"file": "model.glb", "sha256": sha256(candidate)})
    except KeyboardInterrupt:
        state, detail = "cancelled", "supervisor interrupted"
    except (OSError, ValueError, TypeError, KeyError, OverflowError) as exc:
        state, detail = "failed", str(exc)

    with state_lock(job):
        if request.exists():
            state, detail = "cancelled", None
        if state == "succeeded":
            candidate.replace(job / "model.glb")
            record["artifact"] = result
        record.update({"state": state, "finished_at": utc_now(), "elapsed_seconds": round(time.monotonic() - started, 3)})
        if detail:
            record["detail"] = detail
        write_manifest(job, record)
    # trellis.cpp also dumps the mesh as PLY and a copy of the base-color atlas.
    # The accepted GLB embeds both, and diagnostics remain in worker.log.
    for basename in ("candidate.glb", "candidate.ply", "candidate_base.png"):
        (job / basename).unlink(missing_ok=True)
    return {"directory": str(job), **record}


def promote(root: Path, args: argparse.Namespace) -> dict:
    job = job_path(root, args.job)
    with state_lock(job):
        record = read_record(job)
    if record["state"] != "succeeded":
        raise ValueError(f"job is not ready to promote ({record['state']})")
    output = Path(args.output).expanduser().absolute()
    target = output.parent.resolve() / output.name
    if target.suffix.lower() != ".glb" or target.is_relative_to(root):
        raise ValueError("choose a .glb destination outside the job store")
    if target.exists() or target.is_symlink():
        raise ValueError(f"destination already exists: {target}")
    source = job / "model.glb"
    expected = record["artifact"]["sha256"]
    target.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.NamedTemporaryFile(prefix=".trellis-", suffix=".tmp", dir=target.parent, delete=False) as stream:
        temporary = Path(stream.name)
        try:
            with source.open("rb") as asset:
                shutil.copyfileobj(asset, stream)
            stream.flush()
            os.fsync(stream.fileno())
            stream.close()
            if sha256(temporary) != expected:
                raise ValueError("staged GLB hash differs from its manifest")
            if os.name == "nt":
                # Windows rename is atomic within the same filesystem and
                # refuses to replace a concurrent writer's destination.
                temporary.rename(target)
            else:
                os.link(temporary, target)
        finally:
            stream.close()
            temporary.unlink(missing_ok=True)
    return {"state": "promoted", "job_id": args.job, "output": str(target), "sha256": expected,
            "manifest": str(job / "manifest.json")}


def bounded(minimum: int, maximum: int):
    def parse(value: str) -> int:
        number = int(value)
        if not minimum <= number <= maximum:
            raise argparse.ArgumentTypeError(f"expected {minimum}–{maximum}")
        return number
    return parse


def parser() -> argparse.ArgumentParser:
    result = argparse.ArgumentParser(description=__doc__)
    result.add_argument("--jobs-root", type=Path, default=ROOT / "build/trellis/jobs")
    commands = result.add_subparsers(dest="command", required=True)
    for name, implementation in (("doctor", doctor), ("generate", generate)):
        sub = commands.add_parser(name)
        sub.set_defaults(implementation=implementation)
        sub.add_argument("--config", default=os.environ.get("TRELLIS_CONFIG"))
        sub.add_argument("--exe", default=os.environ.get("TRELLIS_EXE"))
        sub.add_argument("--models", default=os.environ.get("TRELLIS_MODELS"))
        sub.add_argument("--resolution", type=int, choices=(512, 1024, 1536), default=512)
        sub.add_argument("--background", choices=("auto", "threshold", "birefnet"), default="auto")
    generate_args = commands.choices["generate"]
    generate_args.add_argument("--name", required=True)
    commands.choices["doctor"].add_argument("--multi-image", action="store_true",
                                           help="check the experimental TRELLIS.2 multi-image worker")
    generate_args.add_argument("--image", required=True, action="append",
                               help="PNG or JPEG reference; repeat in order for 2–8 views of one subject")
    generate_args.add_argument("--fusion", choices=("stochastic", "multidiffusion"),
                               help="multi-image sampler fusion (default: stochastic)")
    generate_args.add_argument("--seed", type=bounded(0, 2147483647), default=42)
    generate_args.add_argument(
        "--faces", type=bounded(1000, 500000),
        help="maximum triangles accepted (also a simplification target if supported by the worker)",
    )
    generate_args.add_argument("--atlas", type=int, choices=(512, 1024, 2048, 4096), default=1024)
    generate_args.add_argument("--standalone", action="store_true",
                               help="allow master files up to 128 MiB (default: 32 MiB for WebEngine import)")
    generate_args.add_argument("--steps", type=bounded(1, 100), default=12)
    generate_args.add_argument("--gpu", type=bounded(0, 63), default=0)
    generate_args.add_argument("--timeout", type=bounded(1, 14400), default=1800, help="worker deadline in seconds")
    generate_args.add_argument("--model-revision", default=os.environ.get("TRELLIS_MODEL_REVISION"))
    generate_args.add_argument("--runtime-revision", default=os.environ.get("TRELLIS_RUNTIME_REVISION"))
    for name, implementation in (("status", status), ("cancel", cancel), ("promote", promote)):
        sub = commands.add_parser(name)
        sub.set_defaults(implementation=implementation)
        if name == "status":
            sub.add_argument("job", nargs="?")
        else:
            sub.add_argument("job")
        if name == "promote":
            sub.add_argument("--output", required=True)
    return result


def main() -> int:
    args = parser().parse_args()
    try:
        result = args.implementation(args.jobs_root.expanduser().resolve(), args)
    except (OSError, ValueError, TypeError, KeyError, subprocess.TimeoutExpired) as exc:
        result = {"state": "error", "detail": str(exc)}
    print(json.dumps(result, allow_nan=False))
    return 1 if result.get("state") in ("error", "failed", "timed_out", "cancelled") else 0


if __name__ == "__main__":
    raise SystemExit(main())
