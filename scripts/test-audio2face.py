"""Deterministic converter/transport tests; these do not run NVIDIA inference."""
import base64
import importlib.util
import io
import json
from pathlib import Path
import tempfile
import threading
import unittest
import urllib.error
import urllib.request
import wave

ROOT = Path(__file__).resolve().parents[1]
SPEC = importlib.util.spec_from_file_location('a2f', ROOT / 'tools/audio2face/a2f.py')
a2f = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(a2f)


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

    def test_rejected_origin_and_invalid_id(self):
        with self.assertRaises(urllib.error.HTTPError) as error:
            urllib.request.urlopen(urllib.request.Request(self.url + '/replay?utterance=1', headers={'Origin': 'http://untrusted.test'}))
        self.assertEqual(error.exception.code, 403)
        with self.assertRaises(urllib.error.HTTPError) as error:
            urllib.request.urlopen(self.url + '/replay?utterance=0')
        self.assertEqual(error.exception.code, 400)


if __name__ == '__main__':
    unittest.main()
