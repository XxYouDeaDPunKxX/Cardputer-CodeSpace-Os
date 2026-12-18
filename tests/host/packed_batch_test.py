import random, struct, unittest, zlib
from PIL import Image
from csos_host import packed_image, protocol
from csos_host.video import VideoProducer
import video_test as helper
import runtime_test as runtime


def source(frame):
    """Public deterministic low-color content; no private desktop recording."""
    palette = ((20, 40, 60), (100, 120, 140), (200, 180, 160), (40, 160, 80))
    randomizer = random.Random(frame)
    colors = 2 if frame == 100 else 4
    image = Image.new('RGB', (320, 240))
    image.putdata([palette[randomizer.randrange(colors)] for _ in range(320 * 240)])
    return image


class PackedBatchTests(unittest.TestCase):
    def test_large_gui_rectangles_fit_two_existing_slots(self):
        for frame, box in (
            (82, (64, 128, 320, 224)),
            (91, (0, 64, 320, 160)),
            (100, (0, 16, 320, 160)),
            (116, (32, 112, 288, 208)),
        ):
            with self.subTest(frame=frame):
                image = source(frame)
                parts = packed_image.plan_packed(image, [box])
                self.assertIsNotNone(parts)
                self.assertEqual(len(parts), 2)
                self.assertEqual(parts[0].box[:2], box[:2])
                self.assertEqual(parts[-1].box[2:], box[2:])
                self.assertEqual(parts[0].box[3], parts[1].box[1])
                for part in parts:
                    self.assertLessEqual(len(part.payload), 8192)
                    self.assertTrue(packed_image.validate_packed(part.box, part.payload))
                    at = 2
                    for _ in range(struct.unpack_from('<H', part.payload)[0]):
                        x, y, w, h, n = struct.unpack_from('<HHHHI', part.payload, at)
                        at += 12
                        expected = b''.join(
                            struct.pack('>H', ((r & 248) << 8) | ((g & 252) << 3) | (b >> 3))
                            for r, g, b in image.crop((x, y, x + w, y + h)).get_flattened_data()
                        )
                        self.assertEqual(zlib.decompress(part.payload[at : at + n]), expected)
                        at += n

    def test_two_rectangles_remain_two_images_in_one_frame(self):
        parts = packed_image.plan_packed(source(123), [(128, 96, 192, 160), (160, 176, 192, 208)])
        self.assertEqual(len(parts), 2)
        self.assertEqual([p.box for p in parts], [(128, 96, 192, 160), (160, 176, 192, 208)])

    def test_three_image_requirement_is_refused_without_partial_plan(self):
        self.assertIsNone(
            packed_image.plan_packed(source(100), [(0, 16, 320, 160), (0, 176, 32, 192)])
        )

    def test_failed_second_image_does_not_commit_source(self):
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
        for n in range(1, 21):
            f.time = n * 0.05
            f.producer.step()
            f.emitted()
        old = f.producer._previous
        before = f.frames.committed_frame
        send = f.producer._send
        seen = []

        def fail(data):
            if data[0] == ord('b'):
                seen.append(1)
                if len(seen) == 2:
                    raise OSError('second packed image refused')
            send(data)

        f.producer._send = fail
        f.capture.image.paste((20, 40, 60), (0, 0, 32, 16))
        f.capture.image.paste((60, 40, 20), (288, 224, 320, 240))
        with self.assertRaisesRegex(OSError, 'second packed image refused'):
            f.producer.step()
        self.assertEqual(f.producer._previous, old)
        self.assertEqual(f.frames.committed_frame, before)

    def test_both_boxes_retire_exact_repair_debt_after_successful_F(self):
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
        for n in range(1, 21):
            f.time = n * 0.05
            f.producer.step()
            f.emitted()
        f.producer._lossless.jpeg_sent(
            f.producer._revision, f.producer._previous, [(288, 224, 320, 240)], 100, 1.0
        )
        f.capture.image.paste((20, 40, 60), (0, 0, 32, 16))
        f.capture.image.paste((60, 40, 20), (288, 224, 320, 240))
        f.time = 1.1
        self.assertTrue(f.producer.step())
        self.assertEqual([k for k, _ in f.emitted()], ['b', 'b', 'F'])
        f.time = 2.0
        self.assertFalse(f.producer.step())
        self.assertEqual(f.emitted(), [])


class PackedBatchSocketTests(unittest.TestCase):
    def test_two_images_and_F_arrive_before_any_replenishment(self):
        f = runtime.RuntimeTests(
            'test_real_socket_first_frame_then_requested_close_releases_owned_capture'
        )
        f.setUp()
        self.addCleanup(f.tearDown)
        owner, thread, peer, result = f.start(
            capabilities=447, audio_claim=lambda: True, audio_stream_factory=f.audio_stream
        )
        self.addCleanup(owner.request_close)
        seen = 0
        f.grant(peer, 2)

        def frame():
            nonlocal seen
            while True:
                k, p = f.record(peer)
                if k in ('T', 'J', 'b'):
                    seen += 1
                    f.grant(peer, seen + 2)
                if k == 'F':
                    f.send(peer, 'A', p[:4])
                    return

        frame()
        f.send(peer, 'Y', b'\1')
        frame()
        f.send(peer, 'K', b'\1shift')
        f.send(peer, 'K', b'\0shift')
        changed = f.capture.image.copy()
        changed.paste((20, 40, 60), (0, 0, 32, 16))
        changed.paste((60, 40, 20), (288, 224, 320, 240))
        f.capture.image = changed
        peer.settimeout(0.75)
        records = [f.record(peer), f.record(peer), f.record(peer)]
        self.assertEqual([k for k, _ in records], ['b', 'b', 'F'])
        self.assertTrue(all(len(p) - 12 <= 8192 for k, p in records if k == 'b'))
        f.send(peer, 'A', records[-1][1][:4])
        f.grant(peer, seen + 4)
        owner.request_close()
        f.stopped(thread)
        self.assertEqual(result, [True])
        self.assertTrue(owner.cleanup_complete)
