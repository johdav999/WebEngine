"""Bake a source dialogue catalog with an existing Audio2Face service."""

import argparse
import hashlib
import json
import re
from pathlib import Path
from tempfile import TemporaryDirectory

from a2f import collect_events, infer_events, read_bounded, read_wav, strict_json, validate_emotions

PRESETS = {"Neutral", "Anger", "Sadness", "Surprise", "Fear", "Disgust", "Skepticism", "Tension"}

def sha256(data):
    return hashlib.sha256(data).hexdigest()


def validate_timeline(timeline, duration):
    if not isinstance(timeline, list) or len(timeline) > 128:
        raise ValueError("Expected an emotion timeline with at most 128 keys")
    previous = -1
    for key in timeline:
        if not isinstance(key, dict) or key.keys() != {"time", "preset", "intensity"}:
            raise ValueError("Emotion keys need time, preset and intensity")
        time, preset, intensity = key["time"], key["preset"], key["intensity"]
        if type(time) not in (float, int) or not previous < time <= duration or time < 0:
            raise ValueError("Emotion key times must be unique, ordered and within the returned WAV")
        if not isinstance(preset, str) or preset not in PRESETS:
            raise ValueError("Unknown emotion preset")
        if type(intensity) not in (float, int) or not 0 <= intensity <= 1:
            raise ValueError("Emotion intensity must be in [0,1]")
        previous = time


def bake(args):
    source = strict_json(read_bounded(args.source))
    if not isinstance(source, list) or not 1 <= len(source) <= 256:
        raise ValueError("Source must be an array of 1 to 256 dialogue entries")
    if not 1 <= len(args.model.encode()) <= 128 or not args.model.isprintable():
        raise ValueError("Specify a model identifier of 1 to 128 bytes")

    entries = []
    stems = set()
    required = {"id", "locale", "take", "text", "wav"}
    for row in source:
        if not isinstance(row, dict) or not required <= row.keys() <= required | {"emotionTimeline"}:
            raise ValueError("Each entry needs id, locale, take, text and wav")
        line_id, locale, take = row["id"], row["locale"], row["take"]
        if (not isinstance(line_id, str) or not re.fullmatch(r"[a-z0-9][a-z0-9_-]{0,63}", line_id)
                or not isinstance(locale, str) or not re.fullmatch(r"[a-z0-9]{1,8}(?:-[a-z0-9]{1,8})*", locale)
                or len(locale) > 32 or type(take) is not int or not 1 <= take <= 9999):
            raise ValueError("Invalid dialogue identity")
        if (not isinstance(row["text"], str) or not row["text"].isprintable()
                or not 1 <= len(row["text"].encode()) <= 512
                or not isinstance(row["wav"], str) or not row["wav"]):
            raise ValueError("Invalid transcript or input WAV path")
        stem = f"line-{line_id}.{locale}.{take}"
        if stem in stems:
            raise ValueError(f"Duplicate take: {stem}")
        if "emotionTimeline" in row:
            validate_timeline(row["emotionTimeline"], 300)
        stems.add(stem)
        entries.append((row, stem))

    config_bytes = read_bounded(args.config) if args.config else None
    emotion_bytes = read_bounded(args.emotions) if args.emotions else None
    config = strict_json(config_bytes) if config_bytes is not None else None
    emotions = validate_emotions(strict_json(emotion_bytes)) if emotion_bytes is not None else None
    if args.output.exists():
        raise ValueError("Output already exists; choose a new directory")
    args.output.parent.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(prefix=".dialogue-", dir=args.output.parent) as temporary:
        stage = Path(temporary) / "catalog"
        stage.mkdir()
        baked = []
        for row, stem in entries:
            source_wav = read_bounded(args.source.parent / row["wav"])
            clip, wav = collect_events(infer_events(source_wav, 1, args.endpoint,
                                                    tls=args.tls, timeout=args.timeout,
                                                    config=config, emotions=emotions))
            curves = json.dumps(clip, ensure_ascii=False, allow_nan=False, separators=(",", ":")).encode()
            rate, pcm = read_wav(wav)
            duration = len(pcm) / (rate * 2)
            if "emotionTimeline" in row:
                validate_timeline(row["emotionTimeline"], duration)
            if (max(len(wav), len(curves)) > 32 * 1024 * 1024
                    or not duration - 1 / rate <= clip["duration"] <= duration + 1 / 30 + 1 / rate):
                raise ValueError(f"Inference result exceeds the runtime asset or timing limits: {stem}")
            (stage / f"{stem}.face.json").write_bytes(curves)
            (stage / f"{stem}.face.wav").write_bytes(wav)
            baked.append({key: value for key, value in row.items() if key != "wav"} | {
                "sourceSha256": sha256(source_wav), "audioSha256": sha256(wav),
                "clipSha256": sha256(curves),
            })
            print(f"Baked {stem} ({clip['duration']:.3f} s)", flush=True)
        catalog = {"version": 1, "model": args.model, "lines": baked}
        if config_bytes is not None:
            catalog["configSha256"] = sha256(config_bytes)
        if emotion_bytes is not None:
            catalog["emotionsSha256"] = sha256(emotion_bytes)
        catalog_bytes = (json.dumps(catalog, ensure_ascii=False, indent=2, allow_nan=False) + "\n").encode()
        if len(catalog_bytes) > 512 * 1024:
            raise ValueError("Dialogue catalog exceeds 512 KiB")
        (stage / "catalog.json").write_bytes(catalog_bytes)
        if args.output.exists():
            raise ValueError("Output already exists; choose a new directory")
        stage.rename(args.output)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path, help="JSON array of id, locale, take, text and wav")
    parser.add_argument("output", type=Path, help="New output catalog directory")
    parser.add_argument("--endpoint", required=True, help="Existing gRPC host:port")
    parser.add_argument("--model", required=True, help="Deployed model/version for provenance")
    parser.add_argument("--config", type=Path)
    parser.add_argument("--emotions", type=Path)
    parser.add_argument("--timeout", type=int, choices=range(1, 601), metavar="SECONDS", default=120)
    parser.add_argument("--tls", action="store_true")
    try:
        bake(parser.parse_args())
    except (ValueError, OSError, RuntimeError) as error:
        parser.exit(1, f"{error}\n")
