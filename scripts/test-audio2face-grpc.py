"""Real NVIDIA protobuf/gRPC transport with a synthetic local servicer, not AI inference."""
import base64
from concurrent.futures import ThreadPoolExecutor
import importlib.util
import io
from pathlib import Path
import threading
import time
import unittest
import wave

import grpc
from nvidia_ace.audio.v1_pb2 import AudioHeader
from nvidia_ace.animation_data.v1_pb2 import AnimationData, SkelAnimationHeader, SkelAnimation, FloatArrayWithTimeCode, AudioWithTimeCode
from nvidia_ace.controller.v1_pb2 import AnimationDataStream, AnimationDataStreamHeader
from nvidia_ace.services.a2f_controller.v1_pb2_grpc import A2FControllerServiceServicer, add_A2FControllerServiceServicer_to_server
from nvidia_ace.status.v1_pb2 import Status

ROOT = Path(__file__).resolve().parents[1]
SPEC = importlib.util.spec_from_file_location('a2f', ROOT / 'tools/audio2face/a2f.py')
a2f = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(a2f)


def wav_data():
    output = io.BytesIO()
    with wave.open(output, 'wb') as stream:
        stream.setnchannels(1)
        stream.setsampwidth(2)
        stream.setframerate(16000)
        stream.writeframes(b'\x00\x00' * 4800)
    return output.getvalue()


class Service(A2FControllerServiceServicer):
    mode = 'normal'
    request_parts = None
    canceled = threading.Event()

    def ProcessAudioStream(self, requests, context):
        parts = list(requests)
        self.request_parts = [p.WhichOneof('stream_part') for p in parts]
        context.add_callback(self.canceled.set)
        if self.mode == 'error':
            yield AnimationDataStream(status=Status(code=3, message='synthetic error'))
            return
        if self.mode == 'early-success':
            yield AnimationDataStream(status=Status(code=0, message='interim success'))
        rate = 24000 if self.mode == 'rounding-seams' else 16000
        yield AnimationDataStream(animation_data_stream_header=AnimationDataStreamHeader(
            audio_header=AudioHeader(samples_per_second=rate, bits_per_sample=16, channel_count=1, audio_format=AudioHeader.AUDIO_FORMAT_PCM),
            skel_animation_header=SkelAnimationHeader(blend_shapes=['JawOpen'])))
        if self.mode == 'wait':
            while context.is_active():
                time.sleep(.01)
            return
        # Deliberately separate all facial frames from the audio message to test joining.
        yield AnimationDataStream(animation_data=AnimationData(skel_animation=SkelAnimation(
            blend_shape_weights=[FloatArrayWithTimeCode(time_code=0, values=[0]),
                                 FloatArrayWithTimeCode(time_code=.1, values=[1]),
                                 FloatArrayWithTimeCode(time_code=.2, values=[0])])) )
        if self.mode == 'rounding-seams':
            for block in range(3):
                for offset, length in ((0, 799), (.0333125, 799), (.066625, 801)):
                    yield AnimationDataStream(animation_data=AnimationData(audio=AudioWithTimeCode(
                        time_code=block / 10 + offset, audio_buffer=b'\x04\x00' * length)))
        else:
            yield AnimationDataStream(animation_data=AnimationData(audio=AudioWithTimeCode(
                time_code=.5 if self.mode == 'gap' else 0, audio_buffer=b'\x00\x00' * 4800)))
        if self.mode not in ('missing-success', 'early-success'):
            yield AnimationDataStream(status=Status(code=0, message='done'))


class Protocol(unittest.TestCase):
    def setUp(self):
        self.service = Service()
        self.service.canceled = threading.Event()
        self.server = grpc.server(ThreadPoolExecutor(max_workers=2))
        add_A2FControllerServiceServicer_to_server(self.service, self.server)
        port = self.server.add_insecure_port('127.0.0.1:0')
        self.endpoint = f'127.0.0.1:{port}'
        self.server.start()

    def tearDown(self):
        self.server.stop(0).wait(2)

    def test_real_protobuf_roundtrip(self):
        events = list(a2f.infer_events(wav_data(), 3, self.endpoint, timeout=5))
        self.assertEqual(self.service.request_parts, ['audio_stream_header', 'audio_with_emotion', 'end_of_audio'])
        self.assertEqual(events[0]['channels'], ['JawOpen'])
        self.assertEqual(events[-1], {'type': 'end', 'utterance': 3})
        self.assertEqual([e['time'] for e in events if e['type'] == 'audio'], [0, .1, .2])
        self.assertLess(next(i for i,e in enumerate(events) if e['type'] == 'audio'),
                        max(i for i,e in enumerate(events) if e['type'] == 'frames'))
        clip, audio = a2f.collect_events(iter(events))
        self.assertEqual(len(clip['frames']), 3)
        self.assertEqual(a2f.read_wav(audio)[1], a2f.read_wav(wav_data())[1])

    def test_error_missing_status_and_timeline_gap(self):
        for mode in ['error', 'missing-success', 'early-success', 'gap']:
            self.service.mode = mode
            with self.subTest(mode=mode), self.assertRaises((RuntimeError, ValueError)):
                list(a2f.infer_events(wav_data(), 3, self.endpoint, timeout=5))

    def test_nim_resampling_rounding_seams_preserve_the_timeline(self):
        self.service.mode = 'rounding-seams'
        _, audio = a2f.collect_events(a2f.infer_events(wav_data(), 3, self.endpoint, timeout=5))
        self.assertEqual(a2f.read_wav(audio), (24000, b'\x04\x00' * 7200))

    def test_disconnect_cancels_upstream(self):
        self.service.mode = 'wait'
        events = a2f.infer_events(wav_data(), 4, self.endpoint, timeout=5)
        self.assertEqual(next(events)['type'], 'begin')
        events.close()
        self.assertTrue(self.service.canceled.wait(2))


if __name__ == '__main__':
    unittest.main()
