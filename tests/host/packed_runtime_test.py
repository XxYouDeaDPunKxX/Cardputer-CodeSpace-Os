import struct, unittest
from PIL import Image
from csos_host import protocol
from csos_host.video import VideoProducer
import video_test as helper
import runtime_test as runtime


class PackedProducerTests(unittest.TestCase):
    def case(self):
        f = helper.SourceVideoProducerTests(
            'test_first_complete_frame_uses_actual_jpeg_geometry_and_negotiated_flags'
        )
        f.setUp()
        self.addCleanup(f.doCleanups)
        f.context = protocol.RecordContext(0x12345678, 275)
        f.producer = VideoProducer(
            f.context, f.view, f.frames, f.capture, f.input, f.send, clock=lambda: f.time
        )
        f.producer.activate_lossless(1)
        f.first()
        for tick in range(1, 21):
            f.time = tick * 0.05
            f.producer.step()
            f.emitted()
        return f

    def test_complete_source_change_is_one_packed_image_then_one_frame(self):
        f = self.case()
        f.time = 1.1
        f.producer.note_input()
        f.capture.image.paste((20, 40, 60), (32, 16, 96, 64))
        f.producer.step()
        records = f.emitted()
        self.assertEqual([k for k, _ in records], ['b', 'F'])
        self.assertEqual(struct.unpack_from('<HHHH', records[0][1]), (32, 16, 64, 48))
        f.time = 2.0
        self.assertFalse(f.producer.step())
        self.assertEqual(f.emitted(), [])

    def test_full_panel_change_preserves_jpeg_motion(self):
        f = self.case()
        f.time = 1.1
        f.capture.image = Image.new('RGB', (320, 240), (20, 40, 60))
        f.producer.step()
        self.assertEqual([k for k, _ in f.emitted()], ['T', 'F'])

    def test_failed_F_never_commits_packed_source(self):
        f = self.case()
        old = f.producer._previous
        frame = f.frames.committed_frame
        send = f.producer._send

        def fail(data):
            if data[0] == ord('F'):
                raise OSError('packed F refused')
            send(data)

        f.producer._send = fail
        f.capture.image.paste((20, 40, 60), (32, 16, 96, 64))
        with self.assertRaisesRegex(OSError, 'packed F refused'):
            f.producer.step()
        self.assertEqual(f.frames.committed_frame, frame)
        self.assertEqual(f.producer._previous, old)
        self.assertIsNone(f.producer.step())


class PackedRuntimeTests(unittest.TestCase):
    def test_real_socket_uses_one_credit_and_one_frame_before_replenishment(self):
        f = runtime.RuntimeTests(
            'test_real_socket_first_frame_then_requested_close_releases_owned_capture'
        )
        f.setUp()
        self.addCleanup(f.tearDown)
        owner, thread, peer, result = f.start(
            capabilities=447, audio_claim=lambda: True, audio_stream_factory=f.audio_stream
        )
        seen = 0
        f.grant(peer, 2)

        def frame():
            nonlocal seen
            while True:
                kind, payload = f.record(peer)
                if kind in ('T', 'J', 'b'):
                    seen += 1
                    f.grant(peer, seen + 2)
                if kind == 'F':
                    f.send(peer, 'A', payload[:4])
                    return

        frame()
        f.send(peer, 'Y', b'\1')
        frame()
        f.send(peer, 'K', b'\1shift')
        f.send(peer, 'K', b'\0shift')
        f.capture.image.paste((20, 40, 60), (32, 16, 96, 64))
        peer.settimeout(0.75)
        kind, payload = f.record(peer)
        self.assertEqual(kind, 'b')
        seen += 1
        kind, payload = f.record(peer)
        self.assertEqual(kind, 'F')
        f.send(peer, 'A', payload[:4])
        f.grant(peer, seen + 2)
        owner.request_close()
        f.stopped(thread)
        self.assertTrue(owner.cleanup_complete)
        self.assertEqual(result, [True])
