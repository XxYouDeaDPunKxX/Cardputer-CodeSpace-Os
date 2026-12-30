"""Bounded source RGB565 repair planning; no socket, frame or input ownership.

Source0592cf7 csos_video.py. Budgets include the new paired record headers.
"""
from array import array
from collections import deque
from dataclasses import dataclass
import sys
import zlib
from .images import covered_tiles, regions_for_tiles


@dataclass(frozen=True)
class LosslessRegion:
    box: tuple
    payload: bytes


def encode_lossless_band(image,box):
    pixels=image.crop(box).get_flattened_data()
    rgb565=array('H',(((r&248)<<8)|((g&252)<<3)|(b>>3) for r,g,b in pixels))
    if sys.byteorder=='little':rgb565.byteswap()
    return zlib.compress(rgb565,level=1)

class LosslessRepair:
    def __init__(self):
        self._enabled=False
        self._revision=self._raw=None
        self._dirty=set()
        self._packets=None
        self._jpeg_bytes=0
        self._ready_at=0.

    def enable(self, version):
        if type(version) is not int or version!=1:return False
        self._enabled=True
        return True

    @property
    def enabled(self):
        return self._enabled

    def jpeg_sent(self, revision, raw, boxes, wire_bytes, now):
        changed=revision!=self._revision or raw!=self._raw
        if revision!=self._revision:
            self._dirty.clear();self._jpeg_bytes=0
        self._revision=revision;self._packets=None
        if not self._enabled:
            self._raw=None
            return
        self._dirty.update(covered_tiles(boxes))
        self._jpeg_bytes=min(16384,self._jpeg_bytes+wire_bytes)
        self._raw=raw
        if changed:self._ready_at=now+.25

    def exact_sent(self,revision,raw,boxes,now):
        changed=revision!=self._revision or raw!=self._raw
        if revision!=self._revision:
            self._dirty.clear();self._jpeg_bytes=0
        self._revision,self._raw=revision,raw
        self._packets=None
        self._dirty.difference_update(covered_tiles(boxes))
        if changed:self._ready_at=now+.25

    def batch(self, image, revision, raw, now, activity_at, fully_acked, pending_jpeg):
        if revision!=self._revision or raw!=self._raw:
            self._packets=None
            return ()
        if (not self._enabled or not self._dirty or pending_jpeg or
                not fully_acked or now<self._ready_at or now<activity_at+.25):return ()
        if self._packets is None:
            remaining=min(16384,self._jpeg_bytes+12288)
            packets=deque()
            for left,top,right,bottom in regions_for_tiles(self._dirty):
                for y in range(top,bottom,16):
                    box=(left,y,right,min(y+16,bottom))
                    payload=encode_lossless_band(image,box)
                    size=20+len(payload)
                    if len(payload)>4057 or size>remaining:
                        self._dirty.clear();self._jpeg_bytes=0;self._packets=None
                        return ()
                    packets.append(LosslessRegion(box,payload));remaining-=size
            self._packets=packets
        batch=[];size=19
        for part in self._packets:
            required=20+len(part.payload)
            if size+required>4096:break
            batch.append(part);size+=required
        return tuple(batch)

    def commit(self, count, now, interval):
        if type(count) is not int or not self._packets or not 1<=count<=len(self._packets):
            raise ValueError('No matching prepared lossless batch')
        for _ in range(count):self._dirty-=covered_tiles((self._packets.popleft().box,))
        self._ready_at=now+interval
        if not self._packets:
            self._dirty.clear();self._jpeg_bytes=0;self._packets=None
