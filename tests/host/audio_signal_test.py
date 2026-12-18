import hashlib
import json
from pathlib import Path
import unittest
from csos_host.audio_signal import AudioCodec


class SourceAudioSignalsTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.codec=AudioCodec()
        cls.source=json.loads((Path(__file__).parents[1]/'audio/source-signals.json').read_text(encoding='utf-8'))

    def test_all_signed16_host_samples_match_original_encoder(self):
        pcm=b''.join(value.to_bytes(2,'little',signed=True) for value in range(-32768,32768))
        encoded=self.codec.encode(pcm)
        self.assertEqual(len(encoded),65536)
        self.assertEqual(hashlib.sha256(encoded).hexdigest(),self.source['host_encode_sha256'])

    def test_all_wire_values_match_original_host_decoder(self):
        pcm=self.codec.decode(bytes(range(256)))
        self.assertEqual(len(pcm),512)
        self.assertEqual(hashlib.sha256(pcm).hexdigest(),self.source['host_decode_sha256'])
        self.assertEqual(pcm[:2],(-32000).to_bytes(2,'little',signed=True))
        self.assertEqual(pcm[-2:],(32000).to_bytes(2,'little',signed=True))

    def test_empty_and_partial_samples(self):
        self.assertEqual(self.codec.encode(b''),b'')
        self.assertEqual(self.codec.decode(b''),b'')
        with self.assertRaises(ValueError):self.codec.encode(b'\x00')

    def test_explicit_little_endian_and_original_rounding(self):
        self.assertEqual(self.codec.encode(b'\x00\x00\xff\xff'),bytes((128,127)))
        self.assertEqual(self.codec.decode(bytes((127,128))),b'\xfd\xff\x03\x00')
