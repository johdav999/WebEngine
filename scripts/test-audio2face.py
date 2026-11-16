"""Deterministic converter/transport tests; these do not run NVIDIA inference."""
import base64
import io
import json
from pathlib import Path
import sys
import tempfile
import threading
import unittest
from unittest.mock import Mock, patch
import urllib.error
import urllib.request
import wave

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools/audio2face'))
import a2f
import local_studio


def wav_data(seconds=.3):
    out = io.BytesIO()
    with wave.open(out, 'wb') as stream:
        stream.setnchannels(1)
        stream.setsampwidth(2)
        stream.setframerate(16000)
        stream.writeframes(b'\x00\x00' * int(16000 * seconds))
    return out.getvalue()


def clip():
    return {'version': 1, 'duration': .3, 'channels': ['JawOpen', 'MouthClose'],
            'frames': [{'time': 0, 'weights': [0, 0]}, {'time': .1, 'weights': [.8, .2]},
                       {'time': .3, 'weights': [0, 0]}]}


class Conversion(unittest.TestCase):
    def test_nvidia_sample_csv(self):
        result = a2f.convert(b',timeCode,blendShapes.JawOpen,blendShapes.MouthClose\n0,0,0,0\n1,0.1,0.8,0.2\n', 'csv', .3)
        self.assertEqual(result['channels'], clip()['channels'])
        self.assertEqual(result['frames'][1], clip()['frames'][1])

    def test_authoring_csv(self):
        result = a2f.convert(b'time_code,JawOpen\n0,0\n0.5,1\n', 'csv')
        self.assertEqual(result['duration'], .5)

    def test_legacy_export(self):
        result = a2f.convert(b'{"facsNames":["jawOpen"],"weightMat":[[0],[1]],"exportFps":30}', 'json')
        self.assertAlmostEqual(result['frames'][1]['time'], 1/30)
        with self.assertRaises(ValueError):
            a2f.convert(b'{"facsNames":["jawOpen"],"weightMat":[[0],[1]]}', 'json')

    def test_engine_roundtrip(self):
        self.assertEqual(a2f.convert(json.dumps(clip()).encode(), 'json'), clip())

    def test_invalid_data(self):
        bad = [b'time,x,x\n0,1,1\n', b'time,x\n0,nan\n', b'time,x\n1,0\n0,0\n',
               b'time,x\n0,0\n0,1\n', b'time,x\n0,1,2\n', b'time,x\n0,9\n']
        for value in bad:
            with self.subTest(value=value), self.assertRaises(ValueError):
                a2f.convert(value, 'csv')
        with self.assertRaises(ValueError):
            a2f.strict_json('{"version":1,"version":2}')
        with self.assertRaises(ValueError):
            a2f.convert(json.dumps(clip()).encode(), 'json', .01)

    def test_invalid_output_preserves_file(self):
        with tempfile.TemporaryDirectory() as directory:
            dest = Path(directory) / 'face.json'
            dest.write_text('valid previous asset')
            source = Path(directory) / 'bad.csv'
            source.write_text('time,x\n0,nan\n')
            self.assertEqual(a2f.main(['convert', str(source), str(dest)]), 1)
            self.assertEqual(dest.read_text(), 'valid previous asset')

    def test_replay_preserves_pcm_and_timing(self):
        events = list(a2f.replay_events(clip(), wav_data(), 19))
        self.assertEqual(events[0]['utterance'], 19)
        self.assertEqual(events[-1]['type'], 'end')
        pcm = b''.join(base64.b64decode(x['pcm16']) for x in events if x['type'] == 'audio')
        self.assertEqual(pcm, a2f.read_wav(wav_data())[1])
        self.assertEqual([x['time'] for x in events if x['type'] == 'audio'], [0, .1, .2])
        frames = [f for e in events if e['type'] == 'frames' for f in e['frames']]
        self.assertEqual(frames, clip()['frames'])

    def test_wav_and_generation_validation(self):
        with self.assertRaises((ValueError, wave.Error, EOFError)):
            a2f.read_wav(b'invalid')
        for identifier in [0, -1, 2**53, 1.5, True]:
            with self.assertRaises(ValueError):
                list(a2f.replay_events(clip(), wav_data(), identifier))
        with self.assertRaises(ValueError):
            list(a2f.replay_events(clip(), wav_data(.1), 1))


class EmotionTimeline(unittest.TestCase):
    def test_keys_follow_audio_chunks_once(self):
        timeline = [{'time': 0, 'emotions': {'joy': .5}},
                    {'time': 1, 'emotions': {'sadness': .3}},
                    {'time': 1.5, 'emotions': {}}]
        validated = a2f.validate_emotions(timeline, 1.5)
        rate, pcm = a2f.read_wav(wav_data(1.5))
        chunks = list(a2f.inference_audio_chunks(pcm, rate, validated))
        self.assertEqual(b''.join(chunk for chunk, keys in chunks), pcm)
        self.assertEqual([key['time_code'] for key in chunks[0][1]], [0])
        self.assertEqual([key['time_code'] for key in chunks[1][1]], [1, 1.5])
        timeline[0]['emotions']['joy'] = 1
        self.assertEqual(chunks[0][1][0]['emotion']['joy'], .5)

    def test_invalid_timeline(self):
        invalid = [{}, [None], [{'time': 0, 'emotions': {'unknown': .5}}],
                   [{'time': 0, 'emotions': {'joy': float('nan')}}],
                   [{'time': .5, 'emotions': {}}, {'time': .5, 'emotions': {}}],
                   [{'time': 2, 'emotions': {}}], [{'time': 0, 'emotions': {}, 'extra': 0}]]
        for timeline in invalid:
            with self.subTest(timeline=timeline), self.assertRaises(ValueError):
                a2f.validate_emotions(timeline, 1)
        self.assertEqual(a2f.validate_emotions(None), [])
        self.assertEqual(a2f.validate_emotions([]), [])

    def test_nvidia_protobuf_encoding_when_available(self):
        try:
            from nvidia_ace.a2f.v1_pb2 import AudioWithEmotion
        except ImportError:
            self.skipTest('Optional NVIDIA bindings unavailable')
        timeline = a2f.validate_emotions([{'time': 0, 'emotions': {'joy': .5}}], 1)
        rate, pcm = a2f.read_wav(wav_data())
        chunk, keys = next(a2f.inference_audio_chunks(pcm, rate, timeline))
        message = AudioWithEmotion(audio_buffer=chunk, emotions=keys)
        decoded = AudioWithEmotion.FromString(message.SerializeToString())
        self.assertEqual(decoded.audio_buffer, pcm)
        self.assertEqual(decoded.emotions[0].emotion['joy'], .5)


class Transport(unittest.TestCase):
    def setUp(self):
        self.server = a2f.BridgeServer(('127.0.0.1', 0), replay=(clip(), wav_data()), origin='http://localhost:8080')
        self.thread = threading.Thread(target=self.server.serve_forever, daemon=True)
        self.thread.start()
        self.url = f'http://127.0.0.1:{self.server.server_port}'

    def tearDown(self):
        self.server.shutdown()
        self.server.server_close()
        self.thread.join(2)

    def test_stream_and_cors(self):
        request = urllib.request.Request(self.url + '/replay?utterance=7', headers={'Origin': 'http://localhost:8080'})
        with urllib.request.urlopen(request, timeout=3) as response:
            self.assertEqual(response.headers['Access-Control-Allow-Origin'], 'http://localhost:8080')
            events = [json.loads(line) for line in response]
        self.assertEqual(events[0]['type'], 'begin')
        self.assertEqual(events[-1], {'type': 'end', 'utterance': 7})

    def test_http_parse_error_before_headers_is_still_returned(self):
        import socket
        with socket.create_connection(('127.0.0.1', self.server.server_port), timeout=3) as client:
            client.sendall(b'GET / HTTP/invalid\r\n\r\n')
            response = bytearray()
            while chunk := client.recv(4096):
                response.extend(chunk)
        self.assertIn(b'400', response)
        self.assertIn(b'Bad request version', response)

    def test_rejected_origin_and_invalid_id(self):
        with self.assertRaises(urllib.error.HTTPError) as error:
            urllib.request.urlopen(urllib.request.Request(self.url + '/replay?utterance=1', headers={'Origin': 'http://untrusted.test'}))
        self.assertEqual(error.exception.code, 403)
        self.assertIsNone(error.exception.headers.get('Access-Control-Allow-Origin'))
        with self.assertRaises(urllib.error.HTTPError) as error:
            urllib.request.urlopen(self.url + '/replay?utterance=0')
        self.assertEqual(error.exception.code, 400)

    def test_managed_startup_requires_local_authorized_valid_wav(self):
        ensure = Mock()
        self.server.ensure_inference = ensure
        self.server.endpoint = '127.0.0.1:52000'
        path = self.url + '/infer?utterance=1'
        allowed = {'Origin': self.server.origin, 'Content-Type': 'audio/wav'}
        invalid = [
            (wav_data(), {**allowed, 'Origin': 'http://untrusted.test'}, 403),
            (wav_data(), {**allowed, 'Host': 'untrusted.test'}, 403),
            (wav_data(), {'Content-Type': 'text/plain'}, 415),
            (b'invalid', allowed, 400),
        ]
        for body, headers, status in invalid:
            with self.assertRaises(urllib.error.HTTPError) as error:
                urllib.request.urlopen(urllib.request.Request(path, data=body, headers=headers), timeout=3)
            self.assertEqual(error.exception.code, status)
        ensure.assert_not_called()
        with patch.object(a2f, 'infer_events', return_value=a2f.replay_events(clip(), wav_data(), 1)):
            with urllib.request.urlopen(urllib.request.Request(path, data=wav_data(), headers=allowed), timeout=3) as response:
                self.assertEqual(json.loads(response.readlines()[-1])['type'], 'end')
        ensure.assert_called_once()

    def test_service_and_request_errors_are_readable_by_allowed_browser(self):
        self.server.endpoint = '127.0.0.1:52000'
        headers = {'Origin': self.server.origin, 'Content-Type': 'audio/wav'}
        path = self.url + '/infer?utterance=1'
        for body, failure, status in [(b'invalid', None, 400),
                                      (wav_data(), RuntimeError('Service is down'), 503)]:
            with patch.object(a2f, 'infer_events', side_effect=failure):
                with self.assertRaises(urllib.error.HTTPError) as error:
                    urllib.request.urlopen(urllib.request.Request(path, data=body, headers=headers), timeout=3)
                self.assertEqual(error.exception.code, status)
                self.assertEqual(error.exception.headers.get_all('Access-Control-Allow-Origin'), [self.server.origin])
        self.server.ensure_inference = Mock(side_effect=RuntimeError('Docker startup failed'))
        with self.assertRaises(urllib.error.HTTPError) as error:
            urllib.request.urlopen(urllib.request.Request(path, data=wav_data(), headers=headers), timeout=3)
        self.assertEqual(error.exception.code, 503)
        self.assertEqual(error.exception.headers.get_all('Access-Control-Allow-Origin'), [self.server.origin])
        self.assertIn('Docker startup failed', error.exception.reason)

    def test_busy_bridge_error_retains_exact_origin_policy(self):
        self.server.slots.acquire(); self.server.slots.acquire()
        try:
            with self.assertRaises(urllib.error.HTTPError) as error:
                urllib.request.urlopen(urllib.request.Request(self.url + '/replay?utterance=1',
                    headers={'Origin': self.server.origin}), timeout=3)
            self.assertEqual(error.exception.code, 429)
            self.assertEqual(error.exception.headers['Access-Control-Allow-Origin'], self.server.origin)
        finally:
            self.server.slots.release(); self.server.slots.release()

    def test_preferred_emotions_forwarded_and_rejected_before_startup(self):
        ensure = Mock()
        self.server.ensure_inference = ensure
        self.server.endpoint = '127.0.0.1:52000'
        self.server.emotions = [{'time': .5, 'emotions': {'joy': .5}}]
        request = urllib.request.Request(self.url + '/infer?utterance=1', data=wav_data(),
                                         headers={'Content-Type': 'audio/wav'})
        with self.assertRaises(urllib.error.HTTPError) as error:
            urllib.request.urlopen(request, timeout=3)
        self.assertEqual(error.exception.code, 400)
        ensure.assert_not_called()
        self.server.emotions = [{'time': 0, 'emotions': {'joy': .5}}]
        with patch.object(a2f, 'infer_events', return_value=a2f.replay_events(clip(), wav_data(), 1)) as infer:
            with urllib.request.urlopen(request, timeout=3) as response:
                self.assertEqual(json.loads(response.readlines()[-1])['type'], 'end')
            self.assertEqual(infer.call_args.kwargs['emotions'], self.server.emotions)


class LocalStartup(unittest.TestCase):
    @unittest.skipUnless(hasattr(__import__('socket'), 'SO_EXCLUSIVEADDRUSE'), 'Windows exclusive sockets')
    def test_managed_listener_cannot_be_stolen_by_reuseaddr(self):
        import socket
        with a2f.LocalHTTPServer(('127.0.0.1', 0), local_studio.StudioFiles) as server:
            with socket.socket() as competing:
                competing.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
                with self.assertRaises(OSError):
                    competing.bind(('127.0.0.1', server.server_port))

    def test_site_uses_configured_host_and_advertises_its_bridge(self):
        from functools import partial
        from http.server import ThreadingHTTPServer
        with tempfile.TemporaryDirectory() as directory:
            (Path(directory) / 'index.html').write_text('studio')
            with ThreadingHTTPServer(('127.0.0.1', 0), partial(local_studio.StudioFiles, directory=directory, bridge_port=8770)) as server:
                worker = threading.Thread(target=server.serve_forever, daemon=True)
                worker.start()
                try:
                    url = f'http://127.0.0.1:{server.server_port}/'
                    with urllib.request.urlopen(url, timeout=3) as response:
                        self.assertEqual(response.read(), b'studio')
                        self.assertEqual(response.headers['X-WebEngine-Facial-Studio'], 'managed')
                        self.assertEqual(response.headers['X-WebEngine-Audio2Face-Bridge'], 'http://127.0.0.1:8770')
                    with self.assertRaises(urllib.error.HTTPError) as error:
                        urllib.request.urlopen(urllib.request.Request(url, headers={'Host': 'untrusted.test'}), timeout=3)
                    self.assertEqual(error.exception.code, 403)
                finally:
                    server.shutdown(); worker.join(2)

    def test_starts_desktop_then_existing_loopback_container(self):
        startup = local_studio.LocalInference('docker.exe')
        inspected = [{
            'Config': {'Image': local_studio.IMAGE},
            'HostConfig': {'PortBindings': {'52000/tcp': [{'HostIp': '127.0.0.1', 'HostPort': '52000'}]}},
            'State': {'Running': False},
        }]
        startup.docker_command = Mock(side_effect=[
            Mock(returncode=1), Mock(returncode=0), Mock(returncode=0),
            Mock(returncode=0, stdout=json.dumps(inspected)), Mock(returncode=0),
        ])
        startup.start_container()
        calls = [call.args for call in startup.docker_command.call_args_list]
        self.assertEqual(calls[1], ('desktop', 'start', '--detach'))
        self.assertEqual(calls[-1], ('--context', 'desktop-linux', 'start', local_studio.CONTAINER))


if __name__ == '__main__':
    unittest.main()
