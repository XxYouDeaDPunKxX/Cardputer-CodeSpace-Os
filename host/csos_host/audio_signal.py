"""Executing source0592cf7 profile5 logarithmic sample codec; no media I/O.

Host rounding/full-resolution encoding intentionally differs from the native
microphone's32-sample bins. These formulas are not a substituted G.711 codec.
Tables are allocated on explicit construction, not module import.
"""
import array
import math
import sys


class AudioCodec:
    def __init__(self):
        self._decode=tuple(round(math.copysign((256**abs(q/127.5-1)-1)/255,q/127.5-1)*32000)
                           for q in range(256))
        self._encode=bytes(max(0,min(255,round((math.copysign(
            math.log1p(255*abs((i-32768)/32000))/math.log(256),i-32768)+1)*127.5)))
                           for i in range(65536))

    def encode(self,pcm):
        samples=array.array('h')
        samples.frombytes(pcm)
        if sys.byteorder!='little':samples.byteswap()
        return bytes(self._encode[sample+32768] for sample in samples)

    def decode(self,encoded):
        samples=array.array('h',(self._decode[value] for value in encoded))
        if sys.byteorder!='little':samples.byteswap()
        return samples.tobytes()
