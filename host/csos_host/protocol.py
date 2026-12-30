"""Bounded protocol1 authentication codecs; no socket or desktop side effects."""

from dataclasses import dataclass
import hmac
import struct

CAP_JPEG = 1
CAP_INPUT = 2
CAP_TOUCH = 4
CAP_PAN = 8
CAP_LOSSLESS = 16
CAP_DUPLEX = 32
CAP_PACKED_LOSSLESS = 256
CAP_TEMPERATURES = 64
IMAGE_ADMISSION = 128
KNOWN_CAPABILITIES = 511
REQUIRED_DESKTOP_CAPABILITIES = CAP_JPEG | CAP_INPUT
RUNTIME_DESKTOP_CAPABILITIES = (
    CAP_JPEG | CAP_INPUT | CAP_TOUCH | CAP_PAN | CAP_LOSSLESS | CAP_PACKED_LOSSLESS | CAP_DUPLEX | IMAGE_ADMISSION
)

FRAME_STRETCHED = 1
FRAME_PLAYBACK_ACTIVE = 2
FRAME_CURSOR_HIDDEN = 4
FRAME_BASE_FLAGS = FRAME_STRETCHED | FRAME_PLAYBACK_ACTIVE | FRAME_CURSOR_HIDDEN
FRAME_OPTION_CAPABILITIES = CAP_TOUCH | CAP_PAN | CAP_LOSSLESS | CAP_DUPLEX


def frame_capability_flags(capabilities):
    # Protocol1 places these negotiated capabilities one bit higher in F flags.
    return (capabilities & FRAME_OPTION_CAPABILITIES) << 1


DESKTOP_IMAGE_LIMIT = 8192
PROBE_IMAGE_LIMIT = 16384


class ProtocolError(ValueError):
    reason = 3


class AuthenticationError(ProtocolError):
    reason = 1


@dataclass(frozen=True)
class Request:
    role: int
    capabilities: int
    attempt: int


def _integer(value, lower, upper):
    return isinstance(value, int) and lower <= value <= upper


def _ascii(value, maximum, required=False):
    if not isinstance(value, str) or len(value) > maximum or (required and not value):
        raise ProtocolError("Invalid text length")
    if any(ord(char) < 32 or ord(char) > 126 for char in value):
        raise ProtocolError("Invalid text encoding")
    return value.encode("ascii")


def _hello(data):
    if not isinstance(data, bytes) or len(data) != 29 or data[:5] != b"CSOS\x01":
        raise ProtocolError("Invalid challenge")
    session = struct.unpack_from("<I", data, 5)[0]
    capabilities = struct.unpack_from("<I", data, 25)[0]
    if not session or capabilities & ~KNOWN_CAPABILITIES:
        raise ProtocolError("Invalid challenge identity/capabilities")
    return session, capabilities


def challenge(session, nonce, capabilities):
    if (
        not _integer(session, 1, 0xFFFFFFFF)
        or not isinstance(nonce, bytes)
        or len(nonce) != 16
        or not _integer(capabilities, 0, KNOWN_CAPABILITIES)
    ):
        raise ProtocolError("Invalid challenge configuration")
    return b"CSOS\x01" + struct.pack("<I", session) + nonce + struct.pack("<I", capabilities)


def parse_reply(hello, reply, pin):
    _, offered = _hello(hello)
    key = _ascii(pin, 64, required=True)
    if not isinstance(reply, bytes) or len(reply) != 54 or reply[:5] != b"CSOC\x01":
        raise ProtocolError("Invalid client reply")
    role, width, height, encoded, requested, attempt = struct.unpack_from("<BHHIII", reply, 5)
    maximum = PROBE_IMAGE_LIMIT if role == 0 else DESKTOP_IMAGE_LIMIT
    if (
        role not in (0, 1)
        or (width, height, encoded) != (320, 240, maximum)
        or not attempt
        or requested & ~KNOWN_CAPABILITIES
        or (role == 0 and requested)
        or (
            role == 1
            and requested & offered & REQUIRED_DESKTOP_CAPABILITIES != REQUIRED_DESKTOP_CAPABILITIES
        )
    ):
        raise ProtocolError("Invalid client negotiation")
    if not hmac.compare_digest(hmac.digest(key, hello + reply[:22], "sha256"), reply[22:]):
        raise AuthenticationError("Desktop authentication rejected")
    return Request(role, requested & offered, attempt)


def acceptance(hello, reply, width, height, name):
    session, offered = _hello(hello)
    if (
        not isinstance(reply, Request)
        or reply.role not in (0, 1)
        or not _integer(reply.capabilities, 0, KNOWN_CAPABILITIES)
        or reply.capabilities & ~offered
        or (reply.role == 0 and reply.capabilities)
        or (
            reply.role == 1
            and reply.capabilities & REQUIRED_DESKTOP_CAPABILITIES != REQUIRED_DESKTOP_CAPABILITIES
        )
        or not _integer(reply.attempt, 1, 0xFFFFFFFF)
        or not _integer(width, 1, 65535)
        or not _integer(height, 1, 65535)
    ):
        raise ProtocolError("Invalid acceptance configuration")
    name = _ascii(name, 63)
    payload = (
        struct.pack(
            "<BHHIIB", reply.role, width, height, reply.capabilities, reply.attempt, len(name)
        )
        + name
    )
    return struct.pack("<BBHI", ord("O"), 0, len(payload), session) + payload


@dataclass(frozen=True)
class RecordContext:
    session: int
    capabilities: int


@dataclass(frozen=True)
class RecordHeader:
    kind: int
    size: int
    session: int


def record_header(kind, size, direction, context):
    _record_shape(kind, size, direction, context)
    return struct.pack("<BBHI", kind, 0, size, context.session)


def parse_record_header(data, direction, context):
    if not isinstance(data, bytes) or len(data) != 8:
        raise ProtocolError("Invalid record header length")
    kind, reserved, size, session = struct.unpack("<BBHI", data)
    _record_shape(kind, size, direction, context)
    if reserved or session != context.session:
        raise ProtocolError("Invalid record identity/reserved bits")
    return RecordHeader(kind, size, session)


def validate_record(header, payload, direction, context):
    if not isinstance(header, RecordHeader) or not isinstance(payload, bytes):
        raise ProtocolError("Invalid record input")
    _record_shape(header.kind, header.size, direction, context)
    if header.session != context.session or len(payload) != header.size:
        raise ProtocolError("Incomplete or foreign record")
    kind = chr(header.kind)
    valid = True
    if direction == "client":
        if kind == "K":
            valid = payload[0] <= 1 and all(32 <= byte <= 126 for byte in payload[1:])
        elif kind == "B":
            valid = payload[0] <= 2 and payload[1] <= 1
        elif kind == "Q":
            valid = payload[0] <= 2
        elif kind in "CGU":
            valid = payload[0] <= 1
        elif kind in "ADV":
            valid = struct.unpack_from("<I", payload)[0] != 0
            if kind == "D":
                x, y, button = struct.unpack_from("<HHB", payload, 4)
                valid = valid and x < 320 and y < 240 and button <= 1
            elif kind == "V":
                x, y = struct.unpack_from("<hh", payload, 4)
                valid = valid and -32 <= x <= 32 and -32 <= y <= 32
        elif kind == "c":
            valid = 2 <= struct.unpack("<Q", payload)[0] <= 4294967297
        elif kind in "um":
            token, epoch = struct.unpack_from("<HH", payload)
            valid = bool(token and epoch) and (kind != "u" or payload[4] <= 1)
    elif kind in "TJb":
        x, y, width, height, encoded = struct.unpack_from("<HHHHI", payload)
        valid = (
            0 < encoded <= DESKTOP_IMAGE_LIMIT
            and encoded == len(payload) - 12
            and x < 320
            and y < 240
            and 0 < width <= 320 - x
            and 0 < height <= 240 - y
            and (kind != "J" or height <= 16)
        )
        if valid and kind == "b":
            from .packed_image import validate_packed
            valid = validate_packed((x,y,x+width,y+height),payload[12:])
    elif kind == "F":
        frame, ratio, zoom, count, quality, monitor, flags = struct.unpack("<IHBBBBB", payload)
        allowed = FRAME_BASE_FLAGS | frame_capability_flags(context.capabilities)
        valid = (
            frame != 0
            and ratio != 0
            and zoom < count
            and quality <= 2
            and monitor != 0
            and not flags & ~allowed
            and (not flags & FRAME_PLAYBACK_ACTIVE or bool(context.capabilities & CAP_DUPLEX))
        )
    elif kind == "X":
        valid = payload[0] <= 5
    elif kind == "S":
        valid = struct.unpack_from("<H", payload)[0] == 240
    elif kind == "i":
        token, epoch, status = struct.unpack("<HHB", payload)
        valid = bool(token and epoch) and status <= 3
    elif kind == "M":
        count, at = payload[0], 1
        valid = count <= 12
        for _ in range(count if valid else 0):
            if at >= len(payload):
                valid = False
                break
            size = payload[at]
            at += 1
            if (
                size > 32
                or len(payload) - at < size + 2
                or any(byte < 32 or byte > 126 for byte in payload[at : at + size])
            ):
                valid = False
                break
            at += size + 2
        valid = valid and at == len(payload)
    if not valid:
        raise ProtocolError("Invalid record payload")


# (minimum bytes, maximum bytes, required capability). Direction is fixed by
# the endpoint owner; M deliberately has different meanings in the two halves.
_HOST_RECORDS = {
    "T": (13, 8204, 1),
    "J": (13, 8204, 16),
    "b": (27, 8204, CAP_LOSSLESS | CAP_PACKED_LOSSLESS),
    "F": (11, 11, 1),
    "H": (0, 0, 0),
    "X": (1, 1, 0),
    "M": (1, 421, 64),
    "S": (242, 242, 32),
    "a": (5, 5, 32),
    "i": (5, 5, 32),
}
_CLIENT_RECORDS = {
    "K": (2, 23, 2),
    "M": (4, 4, 2),
    "B": (2, 2, 2),
    "W": (2, 2, 2),
    "Z": (1, 1, 1),
    "Q": (1, 1, 1),
    "N": (0, 0, 1),
    "R": (0, 0, 1),
    "C": (1, 1, 1),
    "L": (1, 1, 1),
    "G": (1, 1, 64),
    "A": (4, 4, 1),
    "P": (0, 0, 0),
    "D": (9, 9, 4),
    "V": (8, 8, 8),
    "c": (8, 8, IMAGE_ADMISSION),
    "Y": (1, 1, 16),
    "a": (1, 1, 32),
    "U": (1, 1, 32),
    "u": (5, 5, 32),
    "m": (128, 128, 32),
}


def _record_shape(kind, size, direction, context):
    if (
        not isinstance(context, RecordContext)
        or not _integer(context.session, 1, 0xFFFFFFFF)
        or not _integer(context.capabilities, 0, KNOWN_CAPABILITIES)
        or context.capabilities & REQUIRED_DESKTOP_CAPABILITIES != REQUIRED_DESKTOP_CAPABILITIES
        or not _integer(kind, 0, 255)
        or not _integer(size, 0, 65535)
    ):
        raise ProtocolError("Invalid record context")
    table = (
        _HOST_RECORDS if direction == "host" else _CLIENT_RECORDS if direction == "client" else {}
    )
    bounds = table.get(chr(kind))
    if bounds is None:
        raise ProtocolError("Unknown record kind/direction")
    minimum, maximum, required = bounds
    if not minimum <= size <= maximum or context.capabilities & required != required:
        raise ProtocolError("Invalid record size/capability")
