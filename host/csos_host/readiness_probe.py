"""Source operational Basic/PIN/JPEG/frame preflight, mapped to protocol1.

A check sends no P/input/media and cannot renew Cardputer presence. It neither
publishes ports nor declares the complete environment ready by itself.
"""
import argparse
import base64
import hmac
import io
import json
import struct
import sys
from time import monotonic

from PIL import Image
from websockets.exceptions import InvalidStatus
from websockets.sync.client import connect
from . import protocol
from .bridge import BridgeConfig


class ProbeError(RuntimeError):
    pass


class _Wire:
    def __init__(self, websocket):
        self.websocket = websocket
        self.pending = bytearray()
        self.deadline = monotonic() + 15
        self.maximum = 0

    def exact(self, count):
        while len(self.pending) < count:
            remaining = self.deadline - monotonic()
            if remaining <= 0:
                raise TimeoutError('Desktop preflight deadline expired')
            message = self.websocket.recv(timeout=remaining)
            if not isinstance(message, bytes) or not 0 < len(message) <= 4096:
                raise ProbeError('Invalid binary bridge message')
            self.maximum = max(self.maximum, len(message))
            self.pending.extend(message)
        if monotonic() >= self.deadline:
            raise TimeoutError('Desktop preflight deadline expired')
        result = bytes(self.pending[:count])
        del self.pending[:count]
        return result


def _frame(websocket, pin):
    wire = _Wire(websocket)
    hello = wire.exact(29)
    session, offered = protocol._hello(hello)
    if offered & 3 != 3:
        raise ProbeError('Required desktop capabilities are unavailable')
    prefix = b'CSOC\1' + struct.pack('<BHHIII', 1, 320, 240, 8192, 3, 1)
    websocket.send(prefix + hmac.digest(pin.encode('ascii'), hello + prefix, 'sha256'))
    kind, reserved, size, accepted_session = struct.unpack('<BBHI', wire.exact(8))
    if kind != ord('O') or reserved or accepted_session != session or not 14 <= size <= 77:
        raise ProbeError('Invalid desktop acceptance header')
    accepted = wire.exact(size)
    role, width, height, caps, attempt, name_size = struct.unpack_from('<BHHIIB', accepted)
    if role != 1 or not width or not height or caps != 3 or attempt != 1 or size != 14 + name_size:
        raise ProbeError('Invalid desktop acceptance facts')
    protocol._ascii(accepted[14:].decode('ascii'), 63)
    context = protocol.RecordContext(session, 3)
    tiles = 0
    while True:
        header = protocol.parse_record_header(wire.exact(8), 'host', context)
        payload = wire.exact(header.size)
        protocol.validate_record(header, payload, 'host', context)
        kind = chr(header.kind)
        if kind == 'T':
            _, _, width, height, _ = struct.unpack_from('<HHHHI', payload)
            with Image.open(io.BytesIO(payload[12:])) as image:
                if image.format != 'JPEG' or image.size != (width, height):
                    raise ProbeError('Invalid desktop JPEG geometry')
                image.load()
            tiles += 1
        elif kind == 'F':
            if not tiles:
                raise ProbeError('Desktop preflight received an empty first frame')
            frame = struct.unpack_from('<I', payload)[0]
            websocket.send(protocol.record_header(ord('A'), 4, 'client', context) + payload[:4])
            return {'frame': frame, 'jpeg_tiles': tiles, 'max_message_bytes': wire.maximum}
        elif kind != 'H':
            raise ProbeError('Unexpected desktop preflight record')


def check(url, bridge, desktop_pin):
    if not isinstance(bridge, BridgeConfig):
        raise ValueError('Validated service authentication is required')
    protocol._ascii(desktop_pin, 64, required=True)
    def basic(password):
        return 'Basic ' + base64.b64encode((bridge.username + ':' + password).encode('ascii')).decode('ascii')
    cases = ((None, 401), (basic(bridge.password + '.invalid'), 401),
             ('Bearer deliberately-invalid', 403), ('Basic a', 403), (basic(bridge.password), 101))
    for authorization, expected in cases:
        headers = {} if authorization is None else {'Authorization': authorization}
        try:
            with connect(url, subprotocols=['binary'], compression=None, proxy=None,
                         additional_headers=headers, max_size=4096, open_timeout=5, close_timeout=1) as websocket:
                if expected != 101 or websocket.response.status_code != 101 or websocket.subprotocol != 'binary':
                    raise ProbeError('Unexpected service authentication upgrade')
                return _frame(websocket, desktop_pin)
        except InvalidStatus as error:
            if expected == 101 or error.response.status_code != expected or error.response.headers.get('Content-Length') != '0':
                raise ProbeError('Unexpected service authentication refusal') from None


def main(argv=None):
    from .provision import DEFAULT_STATE, load_role
    parser = argparse.ArgumentParser(description='Check service authentication and an actual paired desktop frame')
    parser.add_argument('--url', required=True)
    parser.add_argument('--state', default=DEFAULT_STATE)
    args = parser.parse_args(argv)
    try:
        bridge = load_role(args.state, 'bridge.json')
        desktop = load_role(args.state, 'desktop.json')
        result = check(args.url, bridge, desktop.desktop_pin)
    except Exception:
        print('Desktop authentication/frame preflight failed.', file=sys.stderr)
        return 1
    print(json.dumps(result))
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
