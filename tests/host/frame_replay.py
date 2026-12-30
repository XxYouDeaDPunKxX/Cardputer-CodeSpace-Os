"""Actual host encoder -> native receiver/inbox/codec/display -> copied ACK bytes."""

from pathlib import Path
import random
import struct
import subprocess
import sys
import tempfile
from PIL import Image
from mss.screenshot import ScreenShot
from csos_host import protocol, packed_image
from csos_host.frame_flow import FrameFlow
from csos_host.view import Monitor, DesktopView
from csos_host.video import VideoProducer
from types import SimpleNamespace

context = protocol.RecordContext(0x12345678, 3)


class Capture:
    def __init__(self, image):
        self.image = image

    def monitors(self):
        return (Monitor(0, 0, 320, 240),)

    def grab(self, region):
        box = (
            region['left'],
            region['top'],
            region['left'] + region['width'],
            region['top'] + region['height'],
        )
        return ScreenShot(bytearray(self.image.crop(box).tobytes('raw', 'BGRX')), region)


with tempfile.TemporaryDirectory() as directory:
    for mode in ("solid", "noise"):
        flow = FrameFlow()
        image = (
            Image.new("RGB", (320, 240), (0, 255, 0))
            if mode == "solid"
            else Image.frombytes("RGB", (320, 240), random.Random(42).randbytes(320 * 240 * 3))
        )
        stream = bytearray()
        producer = VideoProducer(
            context,
            DesktopView(False, False),
            flow,
            Capture(image),
            SimpleNamespace(cursor_pos=lambda: (160, 120)),
            stream.extend,
        )
        producer.set_quality(0 if mode == 'solid' else 2)
        assert producer.step() is True
        incoming, outgoing = Path(directory) / "image.bin", Path(directory) / "ack.bin"
        incoming.write_bytes(stream)
        try:
            subprocess.run([sys.argv[1], str(incoming), str(outgoing), mode], check=True)
        except Exception:
            flow.close()
            raise
        ack = outgoing.read_bytes()
        header = protocol.parse_record_header(ack[:8], "client", context)
        protocol.validate_record(header, ack[8:], "client", context)
        assert ack == bytes.fromhex("410004007856341201000000")
        assert flow.acknowledge(struct.unpack("<I", ack[8:])[0])
        assert not flow.acknowledge(1)
        assert flow.committed_frame == 1 and flow.geometry(1).monitor.width == 320
        flow.close()

    for quality in (0, 1):
        context = protocol.RecordContext(0x12345678, 19)
        flow = FrameFlow()
        view = DesktopView(False, False)
        stream = bytearray()
        now = [0.0]
        producer = VideoProducer(
            context,
            view,
            flow,
            Capture(Image.new('RGB', (320, 240), (0, 255, 0))),
            SimpleNamespace(cursor_pos=lambda: (160, 120)),
            stream.extend,
            clock=lambda: now[0],
        )
        producer.set_quality(quality)
        for frame_number in (1, 2, 3):
            if frame_number == 2:
                producer.activate_lossless(1)
                view.refresh()
            if frame_number == 3:
                now[0] = 0.3
            stream.clear()
            assert producer.step() is True
            assert stream[0] == ord('J' if frame_number == 3 else 'T')
            incoming, outgoing = Path(directory) / 'repair.bin', Path(directory) / 'repair-ack.bin'
            incoming.write_bytes(stream)
            subprocess.run(
                [
                    sys.argv[1],
                    str(incoming),
                    str(outgoing),
                    'lossless' if frame_number == 3 else 'solid-lossless',
                    str(frame_number),
                ],
                check=True,
            )
            ack = outgoing.read_bytes()
            assert ack == protocol.record_header(ord('A'), 4, 'client', context) + struct.pack(
                '<I', frame_number
            )
            assert flow.acknowledge(frame_number) and flow.fully_acknowledged
        flow.close()

    context = protocol.RecordContext(0x12345678, 3)
    flow = FrameFlow()
    view = DesktopView(False, False)
    now = [0.0]
    capture = Capture(
        Image.frombytes('RGB', (320, 240), random.Random(71).randbytes(320 * 240 * 3))
    )
    stream = bytearray()
    producer = VideoProducer(
        context,
        view,
        flow,
        capture,
        SimpleNamespace(cursor_pos=lambda: (160, 120)),
        stream.extend,
        clock=lambda: now[0],
        regional=True,
        adaptive=True,
    )
    for frame_number in (1, 2):
        if frame_number == 2:
            now[0] = 0.1
            for x in (0, 288):
                capture.image.paste(
                    Image.frombytes(
                        'RGB', (32, 240), random.Random(73 + x).randbytes(32 * 240 * 3)
                    ),
                    (x, 0),
                )
        stream.clear()
        assert producer.step() is True
        incoming, outgoing = Path(directory) / 'regional.bin', Path(directory) / 'regional-ack.bin'
        incoming.write_bytes(stream)
        subprocess.run(
            [
                sys.argv[1],
                str(incoming),
                str(outgoing),
                'regional' if frame_number == 2 else 'noise',
                str(frame_number),
            ],
            check=True,
        )
        ack = outgoing.read_bytes()
        assert ack == protocol.record_header(ord('A'), 4, 'client', context) + struct.pack(
            '<I', frame_number
        )
        assert flow.acknowledge(frame_number)
        producer.acknowledged()
    metrics = producer.region_metrics
    assert metrics['geometry_choices'] > 0 and metrics['batches'] == {'sent': 2, 'completed': 2}
    flow.close()

    # Selected packed codec: public deterministic pixels, no private recording.
    for boxes in (
        ((32, 16, 96, 64),),
        ((0, 0, 32, 32), (288, 208, 320, 240)),
        ((64, 128, 320, 224),),
    ):
        rng = random.Random(82)
        palette = ((20, 40, 60), (100, 120, 140), (200, 180, 160), (40, 160, 80))
        image = Image.new('RGB', (320, 240))
        image.putdata([palette[rng.randrange(4)] for _ in range(320 * 240)])
        parts = packed_image.plan_packed(image, boxes)
        assert parts is not None and len(parts) == (
            1 if len(boxes) == 1 and boxes[0][2] == 96 else 2
        )
        context = protocol.RecordContext(0x12345678, 447 if len(parts) == 2 else 275)
        stream = bytearray()
        mask = bytearray(320 * 240)
        for part in parts:
            x, y, right, bottom = part.box
            body = (
                struct.pack('<HHHHI', x, y, right - x, bottom - y, len(part.payload)) + part.payload
            )
            header = protocol.record_header(ord('b'), len(body), 'host', context)
            protocol.validate_record(
                protocol.parse_record_header(header, 'host', context), body, 'host', context
            )
            stream.extend(header + body)
            for row in range(y, bottom):
                mask[row * 320 + x : row * 320 + right] = b'\1' * (right - x)
        metadata = struct.pack('<IHBBBBB', 1, 100, 0, 1, 1, 1, 32)
        stream.extend(protocol.record_header(ord('F'), len(metadata), 'host', context) + metadata)
        incoming = Path(directory) / 'packed.bin'
        outgoing = incoming.with_suffix('.ack')
        incoming.write_bytes(stream)
        incoming.with_suffix('.mask').write_bytes(mask)
        incoming.with_suffix('.expected.rgb565').write_bytes(
            b''.join(
                struct.pack('>H', ((r & 248) << 8) | ((g & 252) << 3) | (b >> 3))
                for r, g, b in image.get_flattened_data()
            )
        )
        mode = 'packed-pair' if len(parts) == 2 else 'packed'
        subprocess.run(
            [
                sys.argv[1],
                str(incoming),
                str(outgoing),
                mode,
                '1',
                str(incoming.with_suffix('.mask')),
            ],
            check=True,
        )
        assert outgoing.read_bytes() == protocol.record_header(
            ord('A'), 4, 'client', context
        ) + struct.pack('<I', 1)

    # Structural failures are rejected before the first panel write.
    for offset, replacement in ((20, b'\0\0'), (28, b'\x11\0'), (30, b'\xff' * 4)):
        bad = bytearray(stream)
        bad[offset : offset + len(replacement)] = replacement
        incoming = Path(directory) / 'malformed.bin'
        incoming.write_bytes(bad)
        subprocess.run(
            [
                sys.argv[1],
                str(incoming),
                str(incoming.with_suffix('.ack')),
                'packed-pair-malformed',
            ],
            check=True,
        )
