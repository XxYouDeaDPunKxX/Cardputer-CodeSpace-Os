import importlib.util
import io
import json
from pathlib import Path
import struct
import tempfile
import unittest
import zlib
from unittest.mock import patch

from PIL import Image, ImageDraw
from csos_host import protocol
from csos_host.video import VideoProducer
import video_test as fixture_module

spec = importlib.util.spec_from_file_location(
    'video_sequence_probe', Path(__file__).resolve().parents[2]/'tools/capture_video_sequence.py')
probe_module = importlib.util.module_from_spec(spec)
spec.loader.exec_module(probe_module)


def read_frame(path):
    data = path.read_bytes()
    length = struct.unpack_from('<I', data)[0]
    metadata = json.loads(data[4:4+length])
    at = 4+length
    source = Image.frombytes('RGB', tuple(metadata['size']), data[at:at+metadata['rgb_bytes']])
    at += metadata['rgb_bytes']
    records = []
    while at < len(data):
        kind, length = chr(data[at]), struct.unpack_from('<I', data, at+1)[0]
        at += 5
        records.append((kind, data[at:at+length]))
        at += length
    assert at == len(data)
    return metadata, source, records


class VideoSequenceProbeTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.directory = Path(self.temp.name)/'capture'
        self.fixture = fixture_module.SourceVideoProducerTests(
            'test_first_complete_frame_uses_actual_jpeg_geometry_and_negotiated_flags')
        self.fixture.setUp()
        self.addCleanup(self.fixture.doCleanups)
        self.now = 0

    def prepare(self, **limits):
        self.probe = probe_module.SequenceProbe(self.directory, clock=lambda:self.now, **limits)
        f = self.fixture
        constructor = probe_module.observed_producer(VideoProducer, self.probe)
        f.producer = constructor(f.context, f.view, f.frames, f.capture, f.input, f.send,
                                 clock=lambda:f.time)

    def arm(self):
        (self.directory/'ARM').touch()

    def test_unarmed_probe_preserves_output_and_does_not_store_pixels(self):
        reference = self.fixture.first()
        self.fixture.setUp()
        self.prepare()
        self.assertEqual(self.fixture.first(), reference)
        self.assertEqual(list(self.directory.glob('*.frame')), [])

    def test_recorded_source_and_wire_match_the_actual_successful_step(self):
        self.prepare()
        self.arm()
        sent = self.fixture.first()
        metadata, source, records = read_frame(self.directory/'0000.frame')
        self.assertEqual(records, sent)
        expected = self.fixture.view.render(self.fixture.capture, self.fixture.capture.monitors(),
                                            self.fixture.input).image
        self.assertEqual(source.tobytes(), expected.tobytes())
        self.assertEqual(metadata['frame'], self.fixture.frames.committed_frame)
        self.assertEqual(metadata['capabilities'], self.fixture.context.capabilities)

    def test_failed_f_send_never_publishes_a_complete_frame(self):
        self.prepare()
        self.arm()
        def fail(data):
            if data[0] == ord('F'):
                raise OSError('controlled failed F')
        self.fixture.producer._send = fail
        with self.assertRaises(OSError):
            self.fixture.producer.step()
        self.assertEqual(list(self.directory.glob('*.frame')), [])
        self.assertEqual(json.loads((self.directory/'result.json').read_text())['reason'],
                         'incomplete-step')

    def test_frame_and_time_and_byte_limits_stop_collection(self):
        for limits, expected in (({'frames':1}, 'frame-limit'),
                                 ({'byte_limit':100}, 'byte-limit'),
                                 ({'seconds':1}, 'time-limit')):
            with self.subTest(limits=limits):
                self.directory = Path(self.temp.name)/expected
                self.prepare(**limits)
                self.arm()
                if 'seconds' in limits:
                    self.probe.begin(self.fixture.context, False)
                    self.now = 1_000_000_000
                self.fixture.view.refresh()
                self.fixture.first()
                report = json.loads((self.directory/'result.json').read_text())
                self.assertEqual(report['reason'], expected)
                self.assertLessEqual(report['frame_bytes'], self.probe.byte_limit)
                self.assertLessEqual(report['frames'], self.probe.frames)

    def test_foreign_session_cannot_replace_the_selected_capture(self):
        self.prepare()
        self.arm()
        self.assertTrue(self.probe.begin(self.fixture.context, False))
        self.assertFalse(self.probe.begin(protocol.RecordContext(9, 3), False))
        self.assertEqual(self.probe.owner, self.fixture.context.session)

    def test_io_failure_disables_probe_without_failing_the_desktop(self):
        self.prepare()
        self.arm()
        with patch.object(probe_module.os, 'open', side_effect=OSError('controlled disk failure')):
            self.assertTrue(self.fixture.producer.step())
        self.assertTrue(self.probe.closed)
        self.assertEqual(self.fixture.frames.committed_frame, 1)

    def test_failed_publication_cannot_leave_a_valid_looking_frame(self):
        self.prepare()
        self.arm()
        with patch.object(probe_module.os, 'rename', side_effect=OSError('controlled publish failure')):
            self.fixture.first()
        self.assertEqual(list(self.directory.glob('*.frame')), [])
        self.assertTrue(self.probe.closed)

    def test_launcher_restores_runtime_binding_and_arguments_on_service_failure(self):
        from csos_host import desktop_runtime
        import csos_host.__main__ as service
        original, arguments = desktop_runtime.VideoProducer, probe_module.sys.argv
        def fail():
            self.assertIsNot(desktop_runtime.VideoProducer, original)
            self.assertEqual(probe_module.sys.argv[1:], ['--config', 'private-config.json'])
            raise RuntimeError('controlled service failure')
        with patch.object(service, 'main', side_effect=fail):
            with self.assertRaises(RuntimeError):
                probe_module.main(['--output', str(self.directory), '--',
                                   '--config', 'private-config.json'])
        self.assertIs(desktop_runtime.VideoProducer, original)
        self.assertIs(probe_module.sys.argv, arguments)

    def test_transient_loss_and_later_repair_survive_capture(self):
        self.prepare()
        self.arm()
        f = self.fixture
        f.context = protocol.RecordContext(0x12345678, 19)
        constructor = probe_module.observed_producer(VideoProducer, self.probe)
        f.producer = constructor(f.context, f.view, f.frames, f.capture, f.input, f.send,
                                 clock=lambda:f.time)
        f.producer.set_quality(0)
        # A true-colour hover-like patch deliberately takes the JPEG path before
        # lossless negotiation. The observer must keep the bad intermediate image.
        ImageDraw.Draw(f.capture.image).text((40,40), 'Hover highlight', fill=(0,0,255))
        f.first()
        first = read_frame(self.directory/'0000.frame')
        decoded = Image.open(io.BytesIO(first[2][0][1][12:])).convert('RGB')
        self.assertNotEqual(decoded.crop((32,32,160,64)).tobytes(),
                            first[1].crop((32,32,160,64)).tobytes())
        f.producer.activate_lossless(1)
        f.time = .1
        f.first()
        f.time = .5
        self.assertTrue(f.producer.step())
        f.emitted()
        frames = [read_frame(p) for p in sorted(self.directory.glob('*.frame'))]
        self.assertTrue(any(kind == 'J' for _, _, rows in frames[1:] for kind, _ in rows))
        self.assertEqual(frames[0][1].tobytes(), frames[-1][1].tobytes())
        self.assertFalse(frames[0][0]['lossless_enabled'])
        self.assertTrue(frames[-1][0]['lossless_enabled'])
        canvas = Image.new('RGB', first[1].size)
        for _, _, rows in frames:
            for kind, payload in rows:
                if kind not in ('T', 'J'):
                    continue
                x, y, w, h = struct.unpack_from('<HHHH', payload)
                if kind == 'T':
                    image = Image.open(io.BytesIO(payload[12:])).convert('RGB')
                else:
                    raw = zlib.decompress(payload[12:])
                    image = Image.new('RGB', (w,h))
                    image.putdata([(((v>>11)&31)<<3,((v>>5)&63)<<2,(v&31)<<3)
                                   for (v,) in struct.iter_unpack('>H', raw)])
                canvas.paste(image, (x,y))
        quantize = lambda image:bytes(channel & (252 if index%3 == 1 else 248)
                                     for index, channel in enumerate(image.tobytes()))
        self.assertEqual(quantize(canvas), quantize(frames[-1][1]))


if __name__ == '__main__':
    unittest.main()
