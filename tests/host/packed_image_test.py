import struct, unittest, zlib
from PIL import Image
from csos_host.packed_image import encode_packed, validate_packed


class PackedImageTests(unittest.TestCase):
    def test_single_grid_rectangle_has_exact_independent_bands(self):
        image = Image.new('RGB', (320, 240), (20, 40, 60))
        result = encode_packed(image, (32, 16, 96, 64))
        self.assertIsNotNone(result)
        payload = result.payload
        self.assertLessEqual(len(payload), 8192)
        self.assertTrue(validate_packed(result.box, payload))
        count = struct.unpack_from('<H', payload)[0]
        self.assertEqual(count, 3)
        offset = 2
        expected = struct.pack('>H', ((20 & 248) << 8) | ((40 & 252) << 3) | (60 >> 3))
        for i in range(count):
            x, y, w, h, n = struct.unpack_from('<HHHHI', payload, offset)
            offset += 12
            self.assertEqual((x, y, w, h), (32, 16 + i * 16, 64, 16))
            self.assertEqual(zlib.decompress(payload[offset : offset + n]), expected * (w * h))
            offset += n
        self.assertEqual(offset, len(payload))

    def test_oversize_content_is_not_staged(self):
        import random

        image = Image.frombytes('RGB', (320, 240), random.Random(42).randbytes(320 * 240 * 3))
        self.assertIsNone(encode_packed(image, (0, 0, 320, 240)))

    def test_invalid_descriptors_are_rejected(self):
        part = encode_packed(Image.new('RGB', (320, 240)), (0, 0, 32, 32))
        p = part.payload
        for bad in (b'', p[:-1], p + b'0', b'\0\0' + p[2:], p[:8] + b'\x11\0' + p[10:]):
            self.assertFalse(validate_packed(part.box, bad))

    def test_small_complex_animation_keeps_jpeg_even_when_it_fits_a_slot(self):
        import random

        image = Image.new('RGB', (320, 240))
        image.paste(
            Image.frombytes('RGB', (64, 48), random.Random(42).randbytes(64 * 48 * 3)), (96, 80)
        )
        self.assertIsNone(encode_packed(image, (96, 80, 160, 128)))
