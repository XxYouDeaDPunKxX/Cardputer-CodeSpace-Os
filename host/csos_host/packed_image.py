"""One optional exact image, bounded by the existing encoded slot.

Independent zlib bands reuse the current RGB565 inflater; this is not ZRLE.
"""
from dataclasses import dataclass
import struct
from .images import covered_tiles
from .lossless import encode_lossless_band

# Tight bounds palette analysis before choosing JPEG or exact GUI encoding.
# Count in the negotiated RGB565 space, within existing 32x16 grid cells.
_RGB565_LUT=tuple(n&248 for n in range(256))+tuple(n&252 for n in range(256))+tuple(n&248 for n in range(256))

@dataclass(frozen=True)
class PackedRegion:
    box: tuple
    payload: bytes
    quality: int = -1
    subsampling: int = -1

def validate_packed(box, payload):
    if not isinstance(payload, bytes) or not 15 <= len(payload) <= 8192:
        return False
    try:
        covered_tiles((box,))
        left, top, right, bottom = box
        count = struct.unpack_from('<H', payload)[0]
        if not 1 <= count <= 15:
            return False
        at, row = 2, top
        for _ in range(count):
            if len(payload) - at < 12:
                return False
            x, y, width, height, size = struct.unpack_from('<HHHHI', payload, at)
            at += 12
            if (x != left or y != row or width != right-left or not 1 <= height <= 16
                    or height != min(16,bottom-row) or not 1 <= size <= len(payload)-at):
                return False
            row += height
            at += size
        return at == len(payload) and row == bottom
    except (ValueError,TypeError,struct.error):
        return False

def encode_packed(image, box):
    parts = _encode_packed(image, box, 1)
    return parts[0] if parts else None


def plan_packed(image, boxes):
    """Complete current-source batch within the two existing encoded slots."""
    if not 1 <= len(boxes) <= 2:
        return None
    if len(boxes) == 2:
        first, second = (covered_tiles((box,)) for box in boxes)
        # Motion bounds may already include the separately planned cursor area.
        if first <= second:
            boxes = [boxes[1]]
        elif second <= first:
            boxes = [boxes[0]]
    result = []
    for box in boxes:
        parts = _encode_packed(image, box, 2-len(result))
        if parts is None:
            return None
        result.extend(parts)
    return tuple(result)


def _encode_packed(image, box, limit):
    if limit < 1:
        return None
    covered_tiles((box,))
    left, top, right, bottom = box
    quantized=image.crop(box).point(_RGB565_LUT)
    for y in range(0,bottom-top,16):
        for x in range(0,right-left,32):
            if quantized.crop((x,y,x+32,y+16)).getcolors(256) is None:
                return None
    payload = bytearray(b'\0\0')
    count = 0
    parts = []
    start = top
    for y in range(top,bottom,16):
        band = (left,y,right,min(y+16,bottom))
        compressed = encode_lossless_band(image,band)
        if len(payload)+12+len(compressed) > 8192:
            if not count or len(parts)+1 >= limit:
                return None
            struct.pack_into('<H',payload,0,count)
            parts.append(PackedRegion((left,start,right,y),bytes(payload)))
            payload = bytearray(b'\0\0')
            count, start = 0, y
            if 2+12+len(compressed) > 8192:
                return None
        payload.extend(struct.pack('<HHHHI',left,y,right-left,band[3]-y,len(compressed)))
        payload.extend(compressed)
        count += 1
    struct.pack_into('<H',payload,0,count)
    parts.append(PackedRegion((left,start,right,bottom),bytes(payload)))
    return tuple(parts)
