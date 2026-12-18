"""Source operational preflight, using literal paired records and real JPEGs."""
import base64
import hmac
import io
import json
from contextlib import redirect_stdout, redirect_stderr
from pathlib import Path
import struct
import tempfile
import unittest
from unittest.mock import patch

from PIL import Image
from websockets.datastructures import Headers
from websockets.exceptions import InvalidStatus
from websockets.http11 import Response
from csos_host.bridge import BridgeConfig
from csos_host import readiness_probe as probe


class WebSocket:
    def __init__(self, chunks):
        self.chunks = list(chunks)
        self.sent = []
        self.subprotocol = 'binary'
        self.response = Response(101, 'Switching Protocols', Headers())
        self.closed = False

    def __enter__(self):
        return self

    def __exit__(self, *error):
        self.closed = True

    def recv(self, *, timeout):
        if timeout <= 0:
            raise TimeoutError('fixture receive deadline')
        return self.chunks.pop(0) if self.chunks else b''

    def send(self, data):
        self.sent.append(data)


class ReadinessProbeTests(unittest.TestCase):
    def setUp(self):
        self.config = BridgeConfig('fixture-user', 'fixture-pass')
        self.hello = b'CSOS\1' + struct.pack('<I', 17) + bytes(range(16)) + struct.pack('<I', 63)
        name = b'fixture-host'
        self.accepted = struct.pack('<BBHI', ord('O'), 0, 14 + len(name), 17)
        self.accepted += struct.pack('<BHHIIB', 1, 640, 480, 3, 1, len(name)) + name
        encoded = io.BytesIO()
        Image.new('RGB', (320, 16), (40, 80, 120)).save(encoded, 'JPEG')
        self.jpeg = encoded.getvalue()
        self.tile = self.record('T', struct.pack('<HHHHI', 0, 0, 320, 16, len(self.jpeg)) + self.jpeg)
        self.frame = self.record('F', struct.pack('<IHBBBBB', 7, 100, 0, 1, 1, 1, 1))
        self.peer = WebSocket([self.hello, self.accepted, self.tile + self.frame])
        self.cases = []
        self.status = [401, 401, 403, 403]
        self.length = '0'

    def record(self, kind, body, session=17):
        return struct.pack('<BBHI', ord(kind), 0, len(body), session) + body

    def connect(self, url, **options):
        self.assertEqual(url, 'ws://127.0.0.1:18089/')
        for key, value in {'subprotocols': ['binary'], 'compression': None, 'proxy': None,
                           'max_size': 4096, 'open_timeout': 5, 'close_timeout': 1}.items():
            self.assertEqual(options[key], value)
        self.cases.append(options['additional_headers'].get('Authorization'))
        if len(self.cases) <= len(self.status):
            headers = Headers() if self.length is None else Headers({'Content-Length': self.length})
            raise InvalidStatus(Response(self.status[len(self.cases) - 1], 'Fixture refusal', headers))
        return self.peer

    def check(self):
        with patch.object(probe, 'connect', side_effect=self.connect):
            return probe.check('ws://127.0.0.1:18089/', self.config, 'fixture-pin')

    def test_source_refusals_then_real_jpeg_complete_frame_ack_without_p_or_input(self):
        # Split arbitrary protocol boundaries across binary WebSocket messages.
        raw = self.hello + self.accepted + self.tile + self.frame
        self.peer.chunks = [raw[:3], raw[3:31], raw[31:77], raw[77:]]
        result = self.check()
        self.assertEqual((result['frame'], result['jpeg_tiles']), (7, 1))
        self.assertLessEqual(result['max_message_bytes'], 4096)
        self.assertEqual(self.cases[0], None)
        self.assertEqual(base64.b64decode(self.cases[1][6:]).decode(), 'fixture-user:fixture-pass.invalid')
        self.assertEqual(self.cases[2:], ['Bearer deliberately-invalid', 'Basic a',
                                        'Basic Zml4dHVyZS11c2VyOmZpeHR1cmUtcGFzcw=='])
        prefix = b'CSOC\1' + struct.pack('<BHHIII', 1, 320, 240, 8192, 3, 1)
        self.assertEqual(self.peer.sent, [prefix + hmac.digest(b'fixture-pin', self.hello + prefix, 'sha256'),
                                         struct.pack('<BBHII', ord('A'), 0, 4, 17, 7)])
        self.assertTrue(self.peer.closed)

    def test_missing_or_unframed_refusal_prevents_correct_upgrade(self):
        for length in (None, '1'):
            self.cases.clear(); self.length = length
            with self.assertRaises(probe.ProbeError):
                self.check()
            self.assertEqual(len(self.cases), 1)
        self.cases.clear(); self.length = '0'; self.status[0] = 403
        with self.assertRaises(probe.ProbeError):
            self.check()
        self.assertEqual(len(self.cases), 1)

    def test_text_oversized_empty_or_truncated_message_cannot_be_ready(self):
        for chunks in (['text'], [bytes(4097)], [b''], [self.hello[:10]]):
            self.cases.clear(); self.peer = WebSocket(chunks)
            with self.subTest(chunks=len(chunks)), self.assertRaises(probe.ProbeError):
                self.check()
            self.assertTrue(self.peer.closed)

    def test_unexpected_upgrade_or_missing_binary_negotiation_is_not_ready(self):
        with patch.object(probe, 'connect', return_value=self.peer):
            with self.assertRaises(probe.ProbeError):
                probe.check('ws://127.0.0.1:18089/', self.config, 'fixture-pin')
        self.assertEqual(self.peer.sent, [])
        self.assertTrue(self.peer.closed)
        self.peer = WebSocket([self.hello, self.accepted, self.tile + self.frame])
        self.peer.subprotocol = None
        with self.assertRaises(probe.ProbeError):
            self.check()
        self.assertEqual(self.peer.sent, [])
        self.assertTrue(self.peer.closed)
        self.cases.clear(); self.status.append(401)
        with self.assertRaises(probe.ProbeError):
            self.check()

    def test_wrong_acceptance_or_record_session_is_rejected(self):
        wrong = bytearray(self.accepted); wrong[4:8] = struct.pack('<I', 18)
        wrong_role = bytearray(self.accepted); wrong_role[8] = 0
        for accepted, tile in ((bytes(wrong), self.tile), (bytes(wrong_role), self.tile),
                                (self.accepted, self.record('T', self.tile[8:], session=18))):
            self.cases.clear(); self.peer = WebSocket([self.hello, accepted, tile + self.frame])
            with self.assertRaises((probe.ProbeError, ValueError)):
                self.check()
            self.assertTrue(self.peer.closed)

    def test_wrong_jpeg_geometry_and_empty_frame_cannot_be_acknowledged(self):
        wrong = self.record('T', struct.pack('<HHHHI', 0, 0, 320, 15, len(self.jpeg)) + self.jpeg)
        for records in (wrong + self.frame, self.frame):
            self.cases.clear(); self.peer = WebSocket([self.hello, self.accepted, records])
            with self.assertRaises(probe.ProbeError):
                self.check()
            self.assertEqual(len(self.peer.sent), 1)
            self.assertTrue(self.peer.closed)

    def test_absolute_receive_deadline_does_not_restart_for_partial_messages(self):
        records = [self.hello, self.accepted, self.tile + self.frame]
        for chunks in (records, [b''.join(records)]):
            self.cases.clear(); self.peer = WebSocket(chunks)
            elapsed = [0.]
            original = self.peer.recv
            def partial(*, timeout):
                result = original(timeout=timeout)
                elapsed[0] += 16.
                return result
            self.peer.recv = partial
            with self.subTest(messages=len(chunks)), patch.object(probe, 'monotonic', side_effect=lambda: elapsed[0]):
                with self.assertRaises(TimeoutError):
                    self.check()
            self.assertTrue(self.peer.closed)

    def test_cli_checks_service_and_pin_independently_of_management_credentials(self):
        from csos_host.provision import provision
        with tempfile.TemporaryDirectory() as directory:
            state = Path(directory) / 'state'
            provision(state, {'CSOS_BRIDGE_USER':'fixture-user','CSOS_BRIDGE_PASSWORD':'fixture-pass',
                'CSOS_CXL_PIN':'fixture-pin','CSOS_GH_TOKEN':'fixture-management','CSOS_GH_TOKEN_NO_EXPIRY':'1'})
            (state / 'github.json').write_text('invalid management role')
            output = io.StringIO()
            with patch.object(probe, 'connect', side_effect=self.connect), redirect_stdout(output), redirect_stderr(output):
                result = probe.main(['--url','ws://127.0.0.1:18089/','--state',str(state)])
            self.assertEqual(result, 0)
            self.assertEqual(json.loads(output.getvalue())['frame'], 7)
            self.assertNotIn('fixture-', output.getvalue())


if __name__ == '__main__':
    unittest.main()
