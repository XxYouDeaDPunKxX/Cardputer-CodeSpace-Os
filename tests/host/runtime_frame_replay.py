"""Real host authentication/socket -> actual native presentation -> ACK socket.

Only OS capture/input and SDK/panel I/O are controlled. Three full refreshes
prove native ACK bytes grant host credit; each native invocation is one frame.
"""
import hmac
from pathlib import Path
import random
import socket
import struct
import subprocess
import sys
import tempfile
import threading
from unittest.mock import patch
from PIL import Image
from mss.screenshot import ScreenShot
from csos_host import protocol
from csos_host.session import authenticate,DesktopFacts
from csos_host.desktop_runtime import RuntimeSession
from csos_host.input import ControllerLease
from csos_host.view import Monitor

regional_trial=len(sys.argv)>2 and sys.argv[2]=='regional'
lossless_trial=regional_trial or (len(sys.argv)>2 and sys.argv[2]=='lossless')


class Capture:
    def __init__(self):
        self.image=Image.frombytes('RGB',(320,240),random.Random(42).randbytes(320*240*3))
        if lossless_trial:self.image=Image.new('RGB',(320,240),(0,255,0))
        self.closed=False

    def monitors(self): return (Monitor(0,0,320,240),)

    def grab(self, region):
        box=(region['left'],region['top'],region['left']+region['width'],region['top']+region['height'])
        return ScreenShot(bytearray(self.image.crop(box).tobytes('raw','BGRX')),region)

    def close(self): self.closed=True; return True


class Backend:
    def __init__(self): self.events=[]; self.position=(160,120)
    def cursor_pos(self): return self.position
    def set_cursor(self,x,y): self.position=x,y
    def key(self,name,down): self.events.append((name,down))
    def button(self,*args): raise AssertionError('No button requested')
    def wheel(self,*args): raise AssertionError('No wheel requested')
    def release_transient(self): return True


def exact(sock,size):
    result=b''
    while len(result)<size:
        data=sock.recv(size-len(result)); assert data,'Truncated actual socket record'
        result+=data
    return result


server,peer=socket.socketpair(); peer.settimeout(4)
capture,backend=Capture(),Backend()
owner=[]; result=[]; errors=[]; present=threading.Event()
context=protocol.RecordContext(0x12345678,19 if lossless_trial else 3)


def run():
    try:
        # Control only the opaque identity for the native literal fixture;
        # challenge nonce, HMAC, parsing and actual socket exchange stay real.
        with patch('csos_host.session.secrets.randbelow',return_value=context.session-1):
            authenticated=authenticate(server,'fixture-only',lambda:DesktopFacts(320,240,'Replay',context.capabilities))
        runtime=RuntimeSession(authenticated,capture,backend,ControllerLease(),stretch=True,presence=present.set,
                               regional=regional_trial,adaptive=regional_trial)
        owner.append(runtime); result.append(runtime.run())
    except Exception as error:
        errors.append(error)


thread=threading.Thread(target=run); thread.start()
try:
    hello=exact(peer,29); assert hello[:5]==b'CSOS\1'
    prefix=b'CSOC\1'+struct.pack('<BHHIII',1,320,240,8192,context.capabilities,7)
    peer.sendall(prefix+hmac.digest(b'fixture-only',hello+prefix,'sha256'))
    accepted=exact(peer,8); assert accepted[:2]==b'O\0'
    body=exact(peer,struct.unpack_from('<H',accepted,2)[0])
    assert struct.unpack_from('<BHHII',body)==(1,320,240,context.capabilities,7)
    with tempfile.TemporaryDirectory() as directory:
        incoming,outgoing=Path(directory)/'frame.bin',Path(directory)/'ack.bin'
        repaired=False
        for expected in range(1,6 if lossless_trial else 4):
            if lossless_trial and expected==2:
                peer.sendall(protocol.record_header(ord('C'),1,'client',context)+b'\0'+
                             protocol.record_header(ord('Y'),1,'client',context)+b'\1'+
                             protocol.record_header(ord('R'),0,'client',context))
            elif expected>1 and not lossless_trial:
                peer.sendall(protocol.record_header(ord('R'),0,'client',context))
            records=bytearray()
            while True:
                raw=exact(peer,8); header=protocol.parse_record_header(raw,'host',context)
                payload=exact(peer,header.size); protocol.validate_record(header,payload,'host',context)
                assert chr(header.kind) in ('TJF' if lossless_trial else 'TF')
                if header.kind==ord('J'):repaired=True
                records.extend(raw+payload)
                if header.kind==ord('F'):
                    assert struct.unpack_from('<I',payload)[0]==expected
                    break
            incoming.write_bytes(records)
            mode='lossless' if repaired else 'noise-lossless' if lossless_trial else 'noise'
            subprocess.run([sys.argv[1],str(incoming),str(outgoing),mode,str(expected)],check=True)
            ack=outgoing.read_bytes()
            assert ack==protocol.record_header(ord('A'),4,'client',context)+struct.pack('<I',expected)
            peer.sendall(ack)
            if repaired:break
        if lossless_trial:assert repaired,'Real runtime must send negotiated J after acknowledged JPEG'
        peer.sendall(protocol.record_header(ord('K'),5,'client',context)+b'\1ctrl'+
                     protocol.record_header(ord('P'),0,'client',context))
        assert present.wait(2) and backend.events==[('ctrl',True)]
        owner[0].request_close(); thread.join(3)
        assert not thread.is_alive() and not errors and result==[True]
        assert owner[0].cleanup_complete and capture.closed
        assert backend.events==[('ctrl',True),('ctrl',False)]
        print('PASS actual authenticated runtime socket/native decoder/presentation/ACK credit/input/cleanup')
finally:
    if owner: owner[0].request_close()
    peer.close(); thread.join(3); server.close()
    assert not thread.is_alive(), 'Actual runtime retained a live producer/reader'
