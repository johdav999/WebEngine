#!/usr/bin/env python3
"""Audio2Face interchange tooling. No NVIDIA imports until inference is requested."""
from __future__ import annotations

import argparse
import base64
import csv
import io
import json
import math
import os
import socket
from pathlib import Path
import sys
import tempfile
import threading
import time
import wave
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import parse_qs, urlsplit

MAX_BYTES = 32 * 1024 * 1024
MAX_FRAMES = 65536
MAX_SECONDS = 300.0


def number(value, label, low=0.0, high=MAX_SECONDS):
    if isinstance(value, bool) or not isinstance(value, (int, float)):
        raise ValueError(f"{label} must be a number")
    if not math.isfinite(value) or not low <= value <= high:
        raise ValueError(f"{label} outside [{low}, {high}]")
    return value


def channels_valid(channels):
    if not isinstance(channels, list) or not 1 <= len(channels) <= 128:
        raise ValueError("Expected 1..128 channels")
    if any(not isinstance(x, str) or not x or len(x.encode('utf-8')) > 128 for x in channels):
        raise ValueError("Channel names must be nonempty UTF-8 strings <=128 bytes")
    if len(set(channels)) != len(channels):
        raise ValueError("Duplicate channel names")
    return channels


def frames_valid(frames, channels, previous=-1.0):
    if not isinstance(frames, list) or not 1 <= len(frames) <= MAX_FRAMES:
        raise ValueError("Expected 1..65536 frames")
    for frame in frames:
        if not isinstance(frame, dict):
            raise ValueError("Expected frame object")
        stamp = number(frame.get('time'), 'frame time')
        if stamp <= previous:
            raise ValueError("Frame times must be strictly increasing")
        weights = frame.get('weights')
        if not isinstance(weights, list) or len(weights) != len(channels):
            raise ValueError("Frame weight count does not match channels")
        for weight in weights:
            number(weight, 'weight', -8, 8)
        previous = stamp
    return previous


def validate_clip(clip):
    if not isinstance(clip, dict) or type(clip.get('version')) is not int or clip['version'] != 1:
        raise ValueError("Expected facial clip version 1")
    names = channels_valid(clip.get('channels'))
    duration = number(clip.get('duration'), 'duration')
    if frames_valid(clip.get('frames'), names) > duration:
        raise ValueError("Frame lies beyond duration")
    if len(names) * len(clip['frames']) > 2097152:
        raise ValueError('Facial clip exceeds 2097152 weight values')
    return clip


def strict_json(text):
    def pairs(items):
        result = {}
        for key, value in items:
            if key in result:
                raise ValueError(f"Duplicate JSON key: {key}")
            result[key] = value
        return result
    return json.loads(text, object_pairs_hook=pairs,
                      parse_constant=lambda _: (_ for _ in ()).throw(ValueError('Nonfinite JSON number')))


def read_bounded(path):
    with open(path, 'rb') as stream:
        value = stream.read(MAX_BYTES + 1)
    if len(value) > MAX_BYTES:
        raise ValueError("Input exceeds 32 MiB")
    return value


def convert(data, kind, duration=None, fps=None):
    """NVIDIA sample CSV, legacy export JSON, or the engine's versioned JSON."""
    if len(data) > MAX_BYTES:
        raise ValueError("Input exceeds 32 MiB")
    text = data.decode('utf-8-sig')
    if kind == 'csv':
        rows = csv.reader(io.StringIO(text))
        header = next(rows, None)
        if not header:
            raise ValueError("Missing CSV header")
        time_columns = [i for i, x in enumerate(header) if x in ('timeCode', 'time_code', 'time', 'Timecode')]
        if len(time_columns) != 1:
            raise ValueError("CSV requires exactly one time/timeCode/time_code/Timecode column in seconds")
        time_index = time_columns[0]
        indices = [i for i, x in enumerate(header) if i != time_index and x not in ('', 'Unnamed: 0')]
        names = [header[i].removeprefix('blendShapes.') for i in indices]
        channels_valid(names)
        frames = []
        for row in rows:
            if len(row) != len(header):
                raise ValueError("CSV row width differs from header")
            frames.append({'time': float(row[time_index]), 'weights': [float(row[i]) for i in indices]})
            if len(frames) > MAX_FRAMES:
                raise ValueError("Too many frames")
    elif kind == 'json':
        document = strict_json(text)
        if isinstance(document, dict) and 'version' in document:
            clip = validate_clip(document)
            if duration is not None:
                clip = dict(clip, duration=duration)
            return validate_clip(clip)
        if not isinstance(document, dict) or 'facsNames' not in document or 'weightMat' not in document:
            raise ValueError("Expected engine clip or legacy Audio2Face facsNames/weightMat JSON")
        names = channels_valid(document['facsNames'])
        rate = fps if fps is not None else document.get('exportFps')
        number(rate, 'exportFps (or --fps)', 1, 240)
        matrix = document['weightMat']
        if not isinstance(matrix, list) or len(matrix) > MAX_FRAMES:
            raise ValueError("Invalid weightMat")
        frames = [{'time': i / rate, 'weights': weights} for i, weights in enumerate(matrix)]
    else:
        raise ValueError("Unknown source format")
    if not frames:
        raise ValueError("No animation frames")
    return validate_clip({'version': 1, 'channels': names,
                          'duration': frames[-1]['time'] if duration is None else duration, 'frames': frames})


def atomic_json(path, value):
    payload = json.dumps(value, ensure_ascii=False, allow_nan=False, separators=(',', ':')).encode('utf-8')
    if len(payload) > MAX_BYTES:
        raise ValueError("Output exceeds 32 MiB")
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    fd, temporary = tempfile.mkstemp(prefix=path.name + '.', suffix='.tmp', dir=path.parent)
    try:
        with os.fdopen(fd, 'wb') as stream:
            stream.write(payload)
        os.replace(temporary, path)
    finally:
        if os.path.exists(temporary):
            os.unlink(temporary)


def read_wav(data):
    if len(data) > MAX_BYTES:
        raise ValueError("WAV exceeds 32 MiB")
    with wave.open(io.BytesIO(data), 'rb') as stream:
        rate = stream.getframerate()
        count = stream.getnframes()
        if stream.getnchannels() != 1 or stream.getsampwidth() != 2 or stream.getcomptype() != 'NONE':
            raise ValueError("Expected uncompressed PCM16 mono WAV")
        if not 8000 <= rate <= 48000 or not 0 < count / rate <= MAX_SECONDS:
            raise ValueError("WAV must be 8..48 kHz and 0..300 seconds")
        pcm = stream.readframes(count)
        if len(pcm) != count * 2:
            raise ValueError("Truncated WAV")
    return rate, pcm


def utterance_valid(value):
    # Exact in browser JSON numbers and native uint64.
    if type(value) is not int or not 1 <= value <= 9007199254740991:
        raise ValueError("Utterance must be an integer in [1, 2^53-1]")
    return value


def replay_events(clip, wav, utterance):
    validate_clip(clip)
    utterance_valid(utterance)
    rate, pcm = read_wav(wav)
    if clip['duration'] > len(pcm) / (rate * 2) + .1:
        raise ValueError("Facial clip extends beyond audio")
    yield {'type': 'begin', 'utterance': utterance, 'channels': clip['channels'], 'sampleRate': rate, 'channelsAudio': 1}
    # 100 ms audio chunks and their facial frames: bounded feed compatible with
    # a 256-frame client buffer; frames may include one sample ahead for interpolation.
    cursor = 0
    chunk_bytes = (rate // 10) * 2
    for offset in range(0, len(pcm), chunk_bytes):
        stamp = offset / (rate * 2)
        frames = []
        while cursor < len(clip['frames']) and clip['frames'][cursor]['time'] <= stamp + .1:
            frames.append(clip['frames'][cursor])
            cursor += 1
        if frames:
            yield {'type': 'frames', 'utterance': utterance, 'frames': frames}
        yield {'type': 'audio', 'utterance': utterance, 'time': stamp,
               'pcm16': base64.b64encode(pcm[offset:offset + chunk_bytes]).decode('ascii')}
    if cursor < len(clip['frames']):
        yield {'type': 'frames', 'utterance': utterance, 'frames': clip['frames'][cursor:]}
    yield {'type': 'end', 'utterance': utterance}


def validate_emotions(timeline, duration=MAX_SECONDS):
    """Bounded preferred-emotion keys in source-audio seconds; no NVIDIA dependency."""
    if timeline is None:
        return []
    if not isinstance(timeline, list) or len(timeline) > 4096:
        raise ValueError('Emotion timeline must contain at most 4096 keys')
    known = {'amazement', 'anger', 'cheekiness', 'disgust', 'fear', 'grief',
             'joy', 'outofbreath', 'pain', 'sadness'}
    result, previous = [], -1.0
    for key in timeline:
        if not isinstance(key, dict) or set(key) != {'time', 'emotions'}:
            raise ValueError('Emotion keys require exactly time and emotions')
        stamp = number(key['time'], 'emotion time', 0, duration)
        if stamp <= previous:
            raise ValueError('Emotion times must be strictly increasing')
        weights = key['emotions']
        if not isinstance(weights, dict) or set(weights) - known:
            raise ValueError('Unknown emotion name')
        copied = {name: number(weight, 'emotion weight', 0, 1) for name, weight in weights.items()}
        result.append({'time': stamp, 'emotions': copied})
        previous = stamp
    return result


def inference_audio_chunks(pcm, rate, emotions):
    """Place each validated key in its corresponding one-second PCM chunk once."""
    cursor = 0
    for offset in range(0, len(pcm), rate * 2):
        end = min(offset + rate * 2, len(pcm))
        keys = []
        while cursor < len(emotions) and (emotions[cursor]['time'] < end / (rate * 2)
                or end == len(pcm)):
            key = emotions[cursor]
            keys.append({'time_code': key['time'], 'emotion': key['emotions']})
            cursor += 1
        yield pcm[offset:end], keys


def infer_events(wav, utterance, endpoint, *, tls=False, timeout=120, config=None, emotions=None):
    """Yield engine wire events from the NVIDIA ACE v1.2.0 bidirectional API.

    Generator close/disconnect cancels the RPC. No thread mutates engine state.
    """
    rate, pcm = read_wav(wav)
    utterance_valid(utterance)
    number(timeout, 'timeout', 1, 600)
    emotions = validate_emotions(emotions, len(pcm) / (rate * 2))
    try:
        import grpc
        from google.protobuf.json_format import ParseDict
        from nvidia_ace.audio.v1_pb2 import AudioHeader
        from nvidia_ace.a2f.v1_pb2 import AudioWithEmotion
        from nvidia_ace.controller.v1_pb2 import AudioStream, AudioStreamHeader
        from nvidia_ace.services.a2f_controller.v1_pb2_grpc import A2FControllerServiceStub
    except ImportError as error:
        raise RuntimeError("Inference requires tools/audio2face/requirements-inference.txt and NVIDIA nvidia_ace-1.2.0 wheel; see docs/audio2face.md") from error
    header = AudioStreamHeader(audio_header=AudioHeader(samples_per_second=rate, bits_per_sample=16,
                                channel_count=1, audio_format=AudioHeader.AUDIO_FORMAT_PCM))
    if config:
        if not isinstance(config, dict) or 'audio_header' in config or 'audioHeader' in config:
            raise ValueError("Config must be AudioStreamHeader JSON without audio_header")
        try:
            ParseDict(config, header, ignore_unknown_fields=False)
        except Exception as error:
            raise ValueError('Invalid NVIDIA AudioStreamHeader configuration') from error
    if emotions:
        header.emotion_post_processing_params.enable_preferred_emotion = True
    metadata = []
    key = os.environ.get('NVIDIA_API_KEY')
    function = os.environ.get('A2F_FUNCTION_ID')
    if key:
        if not tls:
            raise ValueError("NVIDIA_API_KEY requires --tls")
        metadata.append(('authorization', 'Bearer ' + key))
    if function:
        metadata.append(('function-id', function))
    channel_options = [('grpc.max_receive_message_length', MAX_BYTES), ('grpc.max_send_message_length', MAX_BYTES)]
    channel = (grpc.secure_channel(endpoint, grpc.ssl_channel_credentials(), options=channel_options) if tls
               else grpc.insecure_channel(endpoint, options=channel_options))

    def requests():
        yield AudioStream(audio_stream_header=header)
        for chunk, keys in inference_audio_chunks(pcm, rate, emotions):
            yield AudioStream(audio_with_emotion=AudioWithEmotion(audio_buffer=chunk, emotions=keys))
        yield AudioStream(end_of_audio=AudioStream.EndOfAudio())

    call = None
    names = None
    previous = -1.0
    audio_frames = 0
    previous_audio_stamp = -1.0
    audio_tail = b''
    emitted_audio = 0
    pending_frames = []
    pending_audio = bytearray()
    frame_count = 0
    success = False
    try:
        call = A2FControllerServiceStub(channel).ProcessAudioStream(requests(), timeout=timeout, metadata=metadata)
        for response in call:
            kind = response.WhichOneof('stream_part')
            success = kind == 'status' and response.status.code == 0
            if kind == 'animation_data_stream_header':
                if names is not None:
                    raise ValueError("Duplicate NVIDIA response header")
                result = response.animation_data_stream_header
                names = channels_valid(list(result.skel_animation_header.blend_shapes))
                ah = result.audio_header
                if ah.bits_per_sample != 16 or ah.channel_count != 1 or ah.audio_format != AudioHeader.AUDIO_FORMAT_PCM:
                    raise ValueError("NVIDIA response requires PCM16 mono audio")
                output_rate = ah.samples_per_second
                number(output_rate, 'output sample rate', 8000, 48000)
                yield {'type': 'begin', 'utterance': utterance, 'channels': names, 'sampleRate': output_rate, 'channelsAudio': 1}
            elif kind == 'animation_data':
                if names is None:
                    raise ValueError("NVIDIA data preceded response header")
                animation = response.animation_data
                frames = [{'time': value.time_code, 'weights': list(value.values)}
                          for value in animation.skel_animation.blend_shape_weights]
                if frames:
                    previous = frames_valid(frames, names, previous)
                    frame_count += len(frames)
                    if frame_count > MAX_FRAMES or frame_count * len(names) > 2097152:
                        raise ValueError("Too many NVIDIA frames")
                    pending_frames.extend(frames)
                audio = animation.audio.audio_buffer
                if audio:
                    stamp = number(animation.audio.time_code, 'NVIDIA audio timestamp')
                    if len(audio) % 2 or stamp <= previous_audio_stamp:
                        raise ValueError("Noncontiguous NVIDIA audio timeline")
                    # NIM's per-packet resampling can round timestamps and PCM
                    # lengths differently, leaving a one-sample seam at 24 kHz.
                    # Preserve the declared timeline without accumulating drift.
                    start_frame = math.floor(stamp * output_rate + 0.5000001)
                    seam = start_frame - audio_frames
                    if seam and (not audio_tail or abs(seam) > 1 or (seam < 0 and len(audio) == 2)):
                        raise ValueError("Noncontiguous NVIDIA audio timeline")
                    if seam == 1:
                        audio = audio_tail + audio
                    elif seam == -1:
                        audio = audio[2:]
                    previous_audio_stamp = stamp
                    audio_tail = audio[-2:]
                    audio_frames += len(audio) // 2
                    number(audio_frames / output_rate, 'NVIDIA audio duration')
                    pending_audio.extend(audio)
                # Join separate NVIDIA animation/audio messages by source time.
                # Never send an entire utterance's frames before its first PCM.
                if len(pending_frames) > 4096 or len(pending_audio) > output_rate * 2 * 8:
                    raise ValueError('NVIDIA response exceeds the bounded eight-second audio / 4096-frame join buffer')
                chunk_bytes = (output_rate // 10) * 2
                while pending_audio and previous >= emitted_audio / (output_rate * 2):
                    count = min(chunk_bytes, len(pending_audio))
                    end = (emitted_audio + count) / (output_rate * 2)
                    split = 0
                    while split < len(pending_frames) and pending_frames[split]['time'] <= end:
                        split += 1
                    batch, pending_frames = pending_frames[:split], pending_frames[split:]
                    for index in range(0, len(batch), 128):
                        yield {'type': 'frames', 'utterance': utterance, 'frames': batch[index:index + 128]}
                    yield {'type': 'audio', 'utterance': utterance,
                           'time': emitted_audio / (output_rate * 2),
                           'pcm16': base64.b64encode(pending_audio[:count]).decode('ascii')}
                    del pending_audio[:count]
                    emitted_audio += count
            elif kind == 'status':
                if response.status.code == 3:
                    raise RuntimeError("Audio2Face returned an error status")
        if names is None or frame_count == 0 or audio_frames == 0 or not success:
            raise RuntimeError("Incomplete Audio2Face result (header, frames, audio and success required)")
        if previous > audio_frames / output_rate + .1:
            raise ValueError('Facial frames extend beyond NVIDIA audio')
        # End-of-utterance trailing audio may have no new frames (silence).
        for index in range(0, len(pending_frames), 128):
            yield {'type': 'frames', 'utterance': utterance, 'frames': pending_frames[index:index + 128]}
        chunk_bytes = (output_rate // 10) * 2
        for offset in range(0, len(pending_audio), chunk_bytes):
            yield {'type': 'audio', 'utterance': utterance,
                   'time': (emitted_audio + offset) / (output_rate * 2),
                   'pcm16': base64.b64encode(pending_audio[offset:offset + chunk_bytes]).decode('ascii')}
        yield {'type': 'end', 'utterance': utterance}
    except grpc.RpcError as error:
        # Avoid copying deployment-specific error metadata into user artifacts.
        raise RuntimeError(f'Audio2Face gRPC failed: {error.code().name}') from None
    finally:
        if call is not None:
            call.cancel()
        channel.close()


def collect_events(events):
    names, rate, frames, pcm = None, None, [], bytearray()
    ended = False
    for event in events:
        if event['type'] == 'begin':
            names, rate = event['channels'], event['sampleRate']
        elif event['type'] == 'frames':
            frames.extend(event['frames'])
        elif event['type'] == 'audio':
            pcm.extend(base64.b64decode(event['pcm16'], validate=True))
        elif event['type'] == 'end':
            ended = True
    if not ended or not names or not frames or not pcm:
        raise ValueError("Incomplete inference")
    clip = validate_clip({'version': 1, 'channels': names,
                          'duration': max(frames[-1]['time'], len(pcm) / (rate * 2)), 'frames': frames})
    output = io.BytesIO()
    with wave.open(output, 'wb') as stream:
        stream.setnchannels(1)
        stream.setsampwidth(2)
        stream.setframerate(rate)
        stream.writeframes(pcm)
    return clip, output.getvalue()


class LocalHTTPServer(ThreadingHTTPServer):
    def server_bind(self):
        # Windows permits a second SO_REUSEADDR listener to steal connections.
        # Keep managed local endpoints exclusive, including against manual servers.
        if hasattr(socket, 'SO_EXCLUSIVEADDRUSE'):
            self.allow_reuse_address = False
            self.socket.setsockopt(socket.SOL_SOCKET, socket.SO_EXCLUSIVEADDRUSE, 1)
        super().server_bind()


class BridgeServer(LocalHTTPServer):
    daemon_threads = True
    def __init__(self, address, *, endpoint=None, tls=False, replay=None, origin=None, timeout=120, config=None,
                 ensure_inference=None, emotions=None):
        prepared_emotions = validate_emotions(emotions)
        super().__init__(address, BridgeHandler)
        self.endpoint, self.tls, self.replay = endpoint, tls, replay
        self.origin, self.inference_timeout, self.config = origin, timeout, config
        self.ensure_inference = ensure_inference
        self.emotions = prepared_emotions
        self.slots = threading.BoundedSemaphore(2)


class BridgeHandler(BaseHTTPRequestHandler):
    # Delimit streaming response by connection close; no unbounded response cache.
    protocol_version = 'HTTP/1.0'
    def log_message(self, *_):
        pass

    def allowed(self):
        origin = self.headers.get('Origin')
        if self.server.ensure_inference is not None:
            hosts = {f'127.0.0.1:{self.server.server_port}', f'localhost:{self.server.server_port}'}
            if self.headers.get('Host') not in hosts:
                return False
        return origin is None or origin == self.server.origin

    def cors(self):
        # Parsing failures can send an HTTP error before headers exist.
        if getattr(self, 'headers', None) is not None and self.allowed() and self.headers.get('Origin') == self.server.origin and self.server.origin:
            self.send_header('Access-Control-Allow-Origin', self.server.origin)
            self.send_header('Vary', 'Origin')

    def end_headers(self):
        # Error responses need the same exact-origin policy as successful streams;
        # otherwise browsers hide the service error behind "Failed to fetch".
        self.cors()
        super().end_headers()

    def do_OPTIONS(self):
        if not self.allowed():
            self.send_error(403)
            return
        self.send_response(204)
        self.send_header('Access-Control-Allow-Methods', 'POST, GET, OPTIONS')
        self.send_header('Access-Control-Allow-Headers', 'Content-Type')
        self.end_headers()

    def do_GET(self):
        self.run_request(False)

    def do_POST(self):
        self.run_request(True)

    def run_request(self, post):
        if not self.allowed():
            self.send_error(403)
            return
        if not self.server.slots.acquire(blocking=False):
            self.send_error(429, 'Two active streams already running')
            return
        events = None
        started = False
        try:
            self.connection.settimeout(15)
            url = urlsplit(self.path)
            query = parse_qs(url.query)
            utterance = utterance_valid(int(query.get('utterance', ['0'])[0]))
            if not post and url.path == '/replay' and self.server.replay:
                events = replay_events(*self.server.replay, utterance)
                paced = True
            elif post and url.path == '/infer' and self.server.endpoint:
                if self.server.ensure_inference and self.headers.get_content_type() != 'audio/wav':
                    self.send_error(415, 'Use Content-Type: audio/wav')
                    return
                if self.headers.get('Transfer-Encoding'):
                    raise ValueError('Chunked upload is unsupported; provide Content-Length')
                length = int(self.headers.get('Content-Length', '0'))
                if not 0 < length <= MAX_BYTES:
                    raise ValueError('WAV body must be 1..32 MiB')
                wav = self.rfile.read(length)
                if len(wav) != length:
                    raise ValueError('Truncated HTTP body')
                rate, pcm = read_wav(wav)
                emotions = validate_emotions(self.server.emotions, len(pcm) / (rate * 2))
                if self.server.ensure_inference:
                    try:
                        self.server.ensure_inference()
                    except RuntimeError as error:
                        self.send_response(503, str(error))
                        self.send_header('Cache-Control', 'no-store')
                        self.end_headers()
                        return
                events = infer_events(wav, utterance, self.server.endpoint, tls=self.server.tls,
                                      timeout=self.server.inference_timeout, config=self.server.config,
                                      emotions=emotions)
                paced = False
            else:
                self.send_error(404)
                return
            first = next(events)  # Validate input/dependencies before publishing success.
            self.send_response(200)
            self.send_header('Content-Type', 'application/x-ndjson; charset=utf-8')
            self.send_header('Cache-Control', 'no-store')
            self.send_header('X-Content-Type-Options', 'nosniff')
            self.end_headers()
            started = True
            began = time.monotonic()
            self.event(first)
            for event in events:
                if paced and event['type'] == 'audio':
                    delay = began + event['time'] - time.monotonic()
                    if delay > 0:
                        time.sleep(delay)
                self.event(event)
        except (BrokenPipeError, ConnectionResetError, TimeoutError):
            pass  # finally closes generator and cancels the upstream RPC.
        except Exception as error:
            if started:
                try:
                    self.event({'type': 'error', 'utterance': utterance, 'message': 'Audio2Face stream failed'})
                except OSError:
                    pass
            else:
                invalid = isinstance(error, (ValueError, wave.Error, EOFError))
                self.send_error(400 if invalid else 503, 'Invalid Audio2Face request' if invalid else
                                'Audio2Face service unavailable; start the local studio helper or check its log')
            print(f'Bridge request failed: {type(error).__name__}', file=sys.stderr)
        finally:
            if events is not None:
                events.close()
            self.server.slots.release()

    def event(self, event):
        self.wfile.write((json.dumps(event, allow_nan=False, separators=(',', ':')) + '\n').encode('utf-8'))
        self.wfile.flush()


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest='command', required=True)
    convert_parser = sub.add_parser('convert', help='Convert NVIDIA CSV/JSON to facial clip')
    convert_parser.add_argument('input', type=Path)
    convert_parser.add_argument('output', type=Path)
    convert_parser.add_argument('--duration', type=float)
    convert_parser.add_argument('--fps', type=float)
    infer = sub.add_parser('infer', help='Run an existing Audio2Face service')
    infer.add_argument('wav', type=Path)
    infer.add_argument('output', type=Path, help='Facial clip output; returned audio saved beside it as .wav')
    serve = sub.add_parser('serve', help='Loopback NDJSON bridge')
    serve.add_argument('--port', type=int, default=8766)
    serve.add_argument('--origin', help='Exact allowed browser Origin, e.g. http://localhost:8080')
    serve.add_argument('--replay-clip', type=Path)
    serve.add_argument('--replay-wav', type=Path)
    for p in (infer, serve):
        p.add_argument('--endpoint', required=p is infer, help='Existing gRPC host:port')
        p.add_argument('--tls', action='store_true')
        p.add_argument('--timeout', type=float, default=120)
        p.add_argument('--config', type=Path, help='AudioStreamHeader protobuf JSON excluding audio_header')
        p.add_argument('--emotions', type=Path, help='Preferred-emotion timeline JSON: [{"time":0,"emotions":{"joy":0.5}}]')
    args = parser.parse_args(argv)
    try:
        if args.command == 'convert':
            clip = convert(read_bounded(args.input), args.input.suffix.lstrip('.').lower(), args.duration, args.fps)
            atomic_json(args.output, clip)
        else:
            config = strict_json(read_bounded(args.config)) if args.config else None
            emotions = validate_emotions(strict_json(read_bounded(args.emotions))) if args.emotions else None
            if args.command == 'infer':
                clip, wav = collect_events(infer_events(read_bounded(args.wav), 1, args.endpoint,
                                          tls=args.tls, timeout=args.timeout, config=config, emotions=emotions))
                # Both fully validated before publishing files. Clip is the final publication marker.
                audio_path = args.output.with_suffix('.wav')
                if audio_path.resolve() in (args.wav.resolve(), args.output.resolve()):
                    raise ValueError('Output audio would overwrite input or facial output')
                if audio_path.exists() or args.output.exists():
                    raise ValueError('Inference output already exists; choose a new output path')
                args.output.parent.mkdir(parents=True, exist_ok=True)
                try:
                    audio_path.write_bytes(wav)
                    atomic_json(args.output, clip)
                except Exception:
                    audio_path.unlink(missing_ok=True)
                    raise
            else:
                if bool(args.replay_clip) != bool(args.replay_wav):
                    raise ValueError('Provide both replay clip and WAV')
                replay = None
                if args.replay_clip:
                    replay = (validate_clip(strict_json(read_bounded(args.replay_clip))), read_bounded(args.replay_wav))
                    next(replay_events(*replay, 1))
                if not args.endpoint and not replay:
                    raise ValueError('Provide --endpoint and/or replay assets')
                with BridgeServer(('127.0.0.1', args.port), endpoint=args.endpoint, tls=args.tls,
                                  replay=replay, origin=args.origin, timeout=args.timeout, config=config,
                                  emotions=emotions) as server:
                    print(f'Audio2Face bridge listening on http://127.0.0.1:{server.server_port}', flush=True)
                    server.serve_forever()
        return 0
    except (ValueError, OSError, RuntimeError, wave.Error) as error:
        print(f'Audio2Face: {error}', file=sys.stderr)
        return 1
    except KeyboardInterrupt:
        return 130


if __name__ == '__main__':
    raise SystemExit(main())
