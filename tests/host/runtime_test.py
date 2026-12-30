import random
import socket
import struct
import threading
import time
import unittest
import zlib
from PIL import Image
from csos_host import protocol
from csos_host.session import AuthenticatedSession, DesktopFacts
from csos_host.input import ControllerLease
from input_test import Backend
from video_test import PanelCapture
from audio_session_test import Stream
try:
    from csos_host.desktop_runtime import RuntimeSession
except ImportError:
    RuntimeSession = None


class Capture(PanelCapture):
    def __init__(self):
        super().__init__(); self.closed = False; self.fail_close = False

    def close(self):
        if self.fail_close: return False
        self.closed = True; return True


class SocketOwner:
    """Real socket I/O; only the checked close result can be controlled."""
    def __init__(self, sock):
        self.sock = sock; self.fail_close = False; self.on_recv = None

    def __getattr__(self, name):
        return getattr(self.sock,name)

    def recv(self, size):
        data = self.sock.recv(size)
        if self.on_recv: self.on_recv(data)
        return data

    def close(self):
        if self.fail_close: raise OSError('Controlled socket close failure')
        self.sock.close()


class RuntimeTests(unittest.TestCase):
    def admission_start(self, **options):
        # Incompressible capture forces >2 actual T records inside one frame.
        self.capture.image=Image.frombytes('RGB',(320,240),random.Random(7).randbytes(320*240*3))
        try:return self.start(capabilities=191,**options)
        except ValueError as error:self.fail(f'The paired runtime must accept negotiated image admission: {error}')

    def grant(self, peer, value, session=None):
        # Literal wire format also exercises header/capability/session validation.
        peer.sendall(struct.pack('<BBHIQ',ord('c'),0,8,session or self.context.session,value))

    def test_image_capacity_wait_allows_audio_input_microphone_and_close_without_frame_ack(self):
        owner,thread,peer,result=self.admission_start(audio_claim=lambda:True,audio_stream_factory=self.audio_stream)
        peer.settimeout(.1)
        with self.assertRaises(socket.timeout):peer.recv(1) # No T bytes before initial grant.
        peer.settimeout(3);self.grant(peer,2)
        self.assertEqual(self.record(peer)[0],'T');self.assertEqual(self.record(peer)[0],'T')
        self.send(peer,'a',b'\x05')
        version,rate,token=struct.unpack('<BHH',self.record(peer)[1])
        self.assertEqual((version,rate),(5,12000));self.assertTrue(token)
        self.send(peer,'U',b'\1');self.wait_audio(lambda:owner._audio.snapshot()['playback'])
        self.audio_streams[0].blocks.put(bytes(480))
        self.assertEqual(self.record(peer),('S',b'\xf0\0'+bytes([128])*240))
        self.send(peer,'u',struct.pack('<HHB',token,1,1))
        self.assertEqual(self.record(peer),('i',struct.pack('<HHB',token,1,1)))
        self.send(peer,'m',struct.pack('<HHI',token,1,0)+bytes([255])*120)
        self.assertEqual(self.record(peer),('i',struct.pack('<HHB',token,1,2)))
        self.assertEqual(next(s for s in self.audio_streams if s.kind=='microphone').written,[b'\0\x7d'*120])
        self.send(peer,'K',b'\1ctrl');self.wait_audio(lambda:('key','ctrl',True) in self.backend.events)
        self.assertEqual(owner._frames.acknowledged_frame,0)
        self.grant(peer,3);self.assertEqual(self.record(peer)[0],'T')
        self.grant(peer,3);self.grant(peer,2)
        peer.settimeout(.1)
        with self.assertRaises(socket.timeout):peer.recv(1) # Duplicate grant buys no fourth image.
        peer.settimeout(3);owner.request_close();self.stopped(thread)
        self.assertEqual(result,[True]);self.assertTrue(owner.cleanup_complete)
        self.assertIn(('key','ctrl',False),self.backend.events)

    def test_invalid_or_foreign_capacity_closes_waiting_session(self):
        for value,session in ((0,None),(1,None),(3,None),(4294967298,None),(2,9)):
            with self.subTest(value=value,session=session):
                self.capture=Capture()
                owner,thread,peer,result=self.admission_start(audio_claim=lambda:True,audio_stream_factory=self.audio_stream)
                self.grant(peer,value,session);self.stopped(thread)
                self.assertEqual(result,[False]);self.assertTrue(owner.cleanup_complete)
                self.assertEqual(self.backend.events,[])

    def test_reconnect_starts_without_capacity_and_replenishment_does_not_ack_geometry(self):
        for _ in range(2):
            self.capture=Capture()
            owner,thread,peer,result=self.start(capabilities=143)
            peer.settimeout(.1)
            with self.assertRaises(socket.timeout):peer.recv(1)
            peer.settimeout(3);self.grant(peer,2)
            frame,tiles=self.frame(peer);self.assertGreater(tiles,0)
            self.assertEqual(owner._frames.acknowledged_frame,0)
            self.send(peer,'A',struct.pack('<I',frame[0]));owner.request_close();self.stopped(thread)
            self.assertEqual(result,[True])

    def test_media_observer_reports_applied_controls_ack_lifetime_and_final_cleanup(self):
        rows=[]
        owner,thread,peer,result=self.start(media_observer=rows.append)
        frame,_=self.frame(peer)
        self.send(peer,'A',struct.pack('<I',frame[0]))
        self.send(peer,'Q',b'\0');self.send(peer,'L',b'\0')
        frame,_=self.frame(peer)
        self.send(peer,'A',struct.pack('<I',frame[0]))
        owner.request_close();thread.join(3)
        self.assertFalse(thread.is_alive());self.assertTrue(rows)
        row=rows[-1]
        self.assertEqual((row['session'],row['q_applied'],row['cap_applied']),(self.context.session,0,0))
        self.assertGreaterEqual(sum(r['ack_count'] for r in rows),1)
        self.assertGreaterEqual(sum(r['video_frames'] for r in rows),2)
        self.assertTrue(row['final']);self.assertTrue(row['cleanup_complete']);self.assertIsNone(row['failure'])
        self.assertNotIn('fixture',repr(rows));self.assertNotIn('Controlled desktop',repr(rows))

    def setUp(self):
        self.assertIsNotNone(RuntimeSession,'The paired socket runtime must own the real pipeline')
        self.context = protocol.RecordContext(0x12345678,15)
        self.capture = Capture(); self.backend = Backend(); self.backend.position = (160,120)
        self.controller = ControllerLease(); self.workers = []; self.audio_streams=[]

    def tearDown(self):
        for stream in self.audio_streams:stream.fail_close=False
        for owner,thread,peer,result in self.workers:
            owner.request_close(); thread.join(3)
            self.assertFalse(thread.is_alive(),'Runtime must release a blocked reader/producer')
            peer.close()
            self.capture.fail_close = self.backend.fail_key_release = False
            owner.retry_cleanup()

    def start(self, *, controller=None, presence=None, socket_owner=None, clock=time.monotonic, capabilities=15, **audio):
        server,peer = socket.socketpair(); peer.settimeout(3)
        self.addCleanup(server.close); self.addCleanup(peer.close)
        server = socket_owner(server) if socket_owner else server
        self.context=protocol.RecordContext(self.context.session,capabilities)
        auth = AuthenticatedSession(protocol.Request(1,capabilities,7),self.context.session,
                                    DesktopFacts(320,240,'Controlled desktop',capabilities),server)
        owner = RuntimeSession(auth,self.capture,self.backend,controller or self.controller,
                               stretch=True,clock=clock,presence=presence,**audio)
        result = []; thread = threading.Thread(target=lambda:result.append(owner.run()))
        self.workers.append((owner,thread,peer,result)); thread.start()
        return owner,thread,peer,result

    def exact(self, peer, size):
        result = b''
        while len(result)<size:
            chunk = peer.recv(size-len(result))
            self.assertTrue(chunk,'Unexpected EOF before complete paired record')
            result += chunk
        return result

    def record(self, peer):
        header = protocol.parse_record_header(self.exact(peer,8),'host',self.context)
        payload = self.exact(peer,header.size)
        protocol.validate_record(header,payload,'host',self.context)
        return chr(header.kind),payload

    def frame(self, peer):
        tiles = 0
        while True:
            kind,payload = self.record(peer)
            if kind=='F': return struct.unpack('<IHBBBBB',payload),tiles
            self.assertEqual(kind,'T'); tiles += 1

    def send(self, peer, kind, payload=b'', context=None):
        peer.sendall(protocol.record_header(ord(kind),len(payload),'client',context or self.context)+payload)

    def stopped(self, thread):
        thread.join(3); self.assertFalse(thread.is_alive(),'Closure must wake both credit and reader waits')

    def test_real_socket_first_frame_then_requested_close_releases_owned_capture(self):
        owner,thread,peer,result = self.start()
        frame,tiles = self.frame(peer)
        self.assertEqual(frame,(1,100,0,1,1,1,25)); self.assertGreater(tiles,0)
        owner.request_close(); self.stopped(thread)
        self.assertEqual(result,[True]); self.assertTrue(owner.closed)
        self.assertTrue(owner.cleanup_complete); self.assertTrue(self.capture.closed)
        self.assertIsNone(owner.failure); self.assertTrue(owner.retry_cleanup())

    def test_complete_commands_ack_view_input_and_presence_use_actual_owners(self):
        present = threading.Event()
        owner,thread,peer,result = self.start(presence=present.set)
        frame,_ = self.frame(peer); self.send(peer,'A',struct.pack('<I',frame[0]))
        for kind,payload in [('K',b'\1ctrl'),('K',b'\1f12'),('K',b'\0f12'),
                             ('M',struct.pack('<hh',8,8)),('B',b'\0\1'),
                             ('W',struct.pack('<bb',-2,3)),('C',b'\0'),('Q',b'\2'),
                             ('L',b'\0'),('Z',b'\0'),('R',b''),('P',b'')]:
            self.send(peer,kind,payload)
        self.assertTrue(present.wait(2),'Only a received authenticated P invokes presence')
        self.assertIn(('key','ctrl',True),self.backend.events)
        self.assertIn(('key','f12',False),self.backend.events)
        self.assertIn(('wheel',-2,3),self.backend.events); self.assertEqual(self.backend.position,(161,121))
        # A command may race a capture already in progress; inspect complete F
        # until the configured view snapshot is emitted, returning real credit.
        for _ in range(3):
            frame,_ = self.frame(peer); self.send(peer,'A',struct.pack('<I',frame[0]))
            if frame[4]==2 and frame[6]==28: break
        self.assertEqual((frame[4],frame[6]),(2,28))
        owner.request_close(); self.stopped(thread)
        self.assertIn(('key','ctrl',False),self.backend.events)
        self.assertIn(('button',0,False),self.backend.events)
        self.assertTrue(owner.cleanup_complete)

    def test_eof_releases_held_input_before_controller_can_be_reused(self):
        pressed = threading.Event(); self.backend.on_key = lambda n,d: pressed.set() if d else None
        owner,thread,peer,result = self.start(); self.frame(peer)
        self.send(peer,'K',b'\1shift'); self.assertTrue(pressed.wait(2)); peer.close()
        self.stopped(thread)
        self.assertEqual(result,[False]); self.assertTrue(owner.cleanup_complete)
        self.assertIn(('key','shift',False),self.backend.events)
        replacement = object(); self.assertTrue(self.controller.claim(replacement))
        self.assertTrue(self.controller.release(replacement))

    def test_close_wakes_producer_blocked_after_two_unacknowledged_frames(self):
        owner,thread,peer,result = self.start(); self.frame(peer)
        self.send(peer,'R'); second,_ = self.frame(peer); self.assertEqual(second[0],2)
        self.send(peer,'R'); owner.request_close(); self.stopped(thread)
        self.assertEqual(result,[True]); self.assertTrue(owner.cleanup_complete)

    def test_malformed_foreign_and_unnegotiated_records_never_inject(self):
        for data in (struct.pack('<BBHI',ord('K'),0,2,9)+b'\1a',
                     struct.pack('<BBHI',ord('K'),0,24,self.context.session),
                     struct.pack('<BBHI',ord('U'),0,1,self.context.session)+b'\1',
                     protocol.record_header(ord('K'),2,'client',self.context)+b'\2a'):
            with self.subTest(data=data):
                self.capture = Capture()
                owner,thread,peer,result = self.start(); self.frame(peer); peer.sendall(data)
                self.stopped(thread); self.assertEqual(result,[False])
                self.assertEqual(self.backend.events,[]); self.assertTrue(owner.cleanup_complete)

    def test_monitor_selection_cannot_move_another_controllers_drag(self):
        holder = object(); self.assertTrue(self.controller.claim(holder))
        self.backend.button(0,True); self.backend.position=(30,40)
        owner,thread,peer,result = self.start()
        first,_ = self.frame(peer)
        self.send(peer,'A',struct.pack('<I',first[0]))
        self.send(peer,'N')
        changed,_ = self.frame(peer)
        self.assertGreater(changed[0],first[0])
        self.assertEqual(self.backend.position,(30,40))
        self.assertIs(self.controller.owner,holder)
        self.assertEqual(self.backend.events,[('button',0,True)])
        self.assertFalse(owner.closed)
        self.backend.button(0,False);self.assertTrue(self.controller.release(holder))

    def test_monitor_recenters_without_claiming_an_available_controller(self):
        self.backend.position=(30,40)
        owner,thread,peer,result = self.start()
        first,_ = self.frame(peer)
        self.send(peer,'A',struct.pack('<I',first[0]))
        self.send(peer,'N');self.frame(peer)
        self.assertEqual(self.backend.position,(160,120))
        self.assertIsNone(self.controller.owner)
        self.assertFalse(owner.closed)

    def test_controller_denial_sends_paired_x4_without_touching_other_owner(self):
        other = object(); self.assertTrue(self.controller.claim(other))
        owner,thread,peer,result = self.start(); self.frame(peer); self.send(peer,'K',b'\1a')
        while True:
            kind,payload = self.record(peer)
            if kind=='X': break
        self.assertEqual(payload,b'\4'); self.stopped(thread)
        self.assertEqual(result,[False]); self.assertEqual(self.backend.events,[])
        self.assertFalse(self.controller.claim(object())); self.assertTrue(self.controller.release(other))

    def test_failed_release_retains_controller_until_explicit_successful_cleanup_retry(self):
        pressed = threading.Event(); self.backend.on_key = lambda n,d: pressed.set() if d else None
        owner,thread,peer,result = self.start(); self.frame(peer)
        self.send(peer,'K',b'\1ctrl'); self.assertTrue(pressed.wait(2))
        self.backend.fail_key_release = True; owner.request_close(); self.stopped(thread)
        self.assertEqual(result,[False]); self.assertFalse(owner.cleanup_complete)
        self.assertFalse(self.controller.claim(object())); self.assertFalse(owner.retry_cleanup())
        self.backend.fail_key_release = False; self.assertTrue(owner.retry_cleanup())
        other = object(); self.assertTrue(self.controller.claim(other)); self.controller.release(other)

    def test_failed_capture_and_socket_close_are_retained_for_retry(self):
        wrappers = []
        def wrap(sock):
            wrapper = SocketOwner(sock); wrappers.append(wrapper); return wrapper
        owner,thread,peer,result = self.start(socket_owner=wrap); self.frame(peer)
        self.capture.fail_close = wrappers[0].fail_close = True
        owner.request_close(); self.stopped(thread)
        self.assertEqual(result,[False]); self.assertFalse(owner.cleanup_complete)
        self.capture.fail_close = wrappers[0].fail_close = False
        self.assertTrue(owner.retry_cleanup()); self.assertTrue(owner.cleanup_complete)

    def test_partial_bytes_do_not_restart_the_absolute_record_deadline(self):
        elapsed = [0.]; received = threading.Event()
        def wrap(sock):
            wrapper = SocketOwner(sock)
            def partial(data):
                elapsed[0] = 11.; received.set()
            wrapper.on_recv = partial; return wrapper
        owner,thread,peer,result = self.start(socket_owner=wrap,clock=lambda:time.monotonic()+elapsed[0])
        self.frame(peer)
        peer.sendall(protocol.record_header(ord('K'),2,'client',self.context)[:1])
        self.assertTrue(received.wait(2)); self.stopped(thread)
        self.assertEqual(result,[False]); self.assertEqual(self.backend.events,[])
        self.assertTrue(owner.cleanup_complete)

    def test_probe_and_unsupported_capabilities_are_rejected_without_socket_or_capture_io(self):
        for role,caps,sock in ((0,0,None),(0,3,object()),(1,35,object()),(1,3,None)):
            auth = AuthenticatedSession(protocol.Request(role,caps,1),1,DesktopFacts(320,240,'test',caps),sock)
            with self.assertRaises(ValueError):
                RuntimeSession(auth,self.capture,self.backend,self.controller,stretch=True)
        self.assertFalse(self.capture.closed); self.assertEqual(self.backend.events,[])

    def test_real_socket_negotiated_y_refusal_then_activation_repairs_with_actual_zlib_and_ack(self):
        owner,thread,peer,result=self.start(capabilities=31)
        frame,_=self.frame(peer);self.assertTrue(frame[-1]&32)
        self.send(peer,'A',struct.pack('<I',frame[0]));self.send(peer,'Y',b'\2');self.send(peer,'R')
        frame,_=self.frame(peer);self.send(peer,'A',struct.pack('<I',frame[0]))
        self.capture.image=Image.new('RGB',(320,240),(0,0,255))
        self.send(peer,'Y',b'\1');self.send(peer,'R')
        repaired=completed=False
        for _ in range(64):
            kind,payload=self.record(peer)
            if kind=='J':
                x,y,w,h,size=struct.unpack_from('<HHHHI',payload)
                self.assertLessEqual(h,16);self.assertEqual(size,len(payload)-12)
                raw=zlib.decompress(payload[12:]);self.assertEqual(len(raw),w*h*2)
                if (x,y)==(0,0):self.assertEqual(raw[:2],b'\x00\x1f')
                repaired=True
            elif kind=='F':
                self.send(peer,'A',payload[:4])
                if repaired:completed=True;break
            else:self.assertEqual(kind,'T')
        self.assertTrue(repaired and completed)
        owner.request_close();self.stopped(thread)
        self.assertEqual(result,[True]);self.assertTrue(owner.cleanup_complete)

    def test_unnegotiated_y_cannot_activate_a_lossless_owner(self):
        owner,thread,peer,result=self.start();self.frame(peer)
        self.send(peer,'Y',b'\1',context=protocol.RecordContext(self.context.session,31))
        self.stopped(thread);self.assertEqual(result,[False]);self.assertTrue(owner.cleanup_complete)

    def test_partial_record_write_failure_does_not_append_goodbye_or_report_success(self):
        class ShortWrite(SocketOwner):
            calls = 0
            def send(self,data):
                self.calls += 1
                if self.calls>1: raise OSError('Sensitive peer data must not enter diagnostics')
                return self.sock.send(data[:9])
        owner,thread,peer,result = self.start(socket_owner=ShortWrite)
        self.stopped(thread)
        incoming = b''
        while True:
            chunk = peer.recv(8192)
            if not chunk: break
            incoming += chunk
        self.assertEqual(len(incoming),9); self.assertEqual(incoming[:1],b'T')
        self.assertEqual(result,[False]); self.assertTrue(owner.cleanup_complete)
        self.assertEqual(owner.failure,'video:OSError')

    def test_external_cleanup_cannot_close_a_live_capture_or_reader(self):
        owner,thread,peer,result = self.start(); self.frame(peer)
        self.assertFalse(owner.retry_cleanup()); self.assertFalse(self.capture.closed)
        owner.request_close(); self.stopped(thread)
        self.assertEqual(result,[True]); self.assertTrue(owner.retry_cleanup())
        with self.assertRaises(RuntimeError): owner.run()

    def test_transient_capture_failure_retries_without_ending_the_authenticated_session(self):
        present=threading.Event(); self.capture.failed=True
        owner,thread,peer,result=self.start(presence=present.set)
        self.send(peer,'P')
        self.assertTrue(present.wait(2),'Reader/liveness must continue during source500ms capture recovery')
        self.assertTrue(thread.is_alive(),'A transient capture failure must not disconnect Linux')
        self.capture.failed=False
        frame,_=self.frame(peer); self.assertEqual(frame[0],1)
        owner.request_close(); self.stopped(thread)
        self.assertEqual(result,[True]); self.assertTrue(owner.cleanup_complete)

    def audio_stream(self, kind, token=0, epoch=0):
        stream=Stream(kind,token,epoch);stream.pulse_ready=True
        self.audio_streams.append(stream);return stream

    def wait_audio(self, predicate):
        deadline=time.monotonic()+3
        while not predicate() and time.monotonic()<deadline:time.sleep(.002)
        self.assertTrue(predicate(),'Expected audio/cleanup state did not occur')

    def audio_record(self, peer, expected):
        deadline=time.monotonic()+3
        while time.monotonic()<deadline:
            peer.settimeout(max(.001,deadline-time.monotonic()))
            kind,payload=self.record(peer)
            if kind==expected:
                peer.settimeout(3);return payload
            if kind=='F':self.send(peer,'A',payload[:4])
        self.fail('Expected paired audio record before deadline')

    def start_audio(self, **options):
        owner,thread,peer,result=self.start(capabilities=63,audio_claim=lambda:True,audio_stream_factory=self.audio_stream,**options)
        frame,_=self.frame(peer);self.assertEqual(frame[-1]&0x40,0x40)
        self.send(peer,'A',struct.pack('<I',frame[0]));self.send(peer,'a',b'\x05')
        version,rate,token=struct.unpack('<BHH',self.audio_record(peer,'a'))
        self.assertEqual((version,rate),(5,12000));self.assertTrue(token)
        self.wait_audio(lambda:any(s.kind=='monitor' for s in self.audio_streams))
        return owner,thread,peer,result,token

    def test_real_socket_negotiated_duplex_keeps_input_ack_and_independent_playback(self):
        owner,thread,peer,result,token=self.start_audio()
        self.send(peer,'U',b'\x01');self.wait_audio(lambda:owner._audio.snapshot()['playback'])
        self.audio_streams[0].blocks.put(bytes(480))
        self.assertEqual(self.audio_record(peer,'S'),b'\xf0\x00'+bytes([128])*240)
        self.send(peer,'u',struct.pack('<HHB',token,1,1))
        self.assertEqual(self.audio_record(peer,'i'),struct.pack('<HHB',token,1,1))
        self.send(peer,'m',struct.pack('<HHI',token,1,0)+bytes([255])*120)
        self.assertEqual(self.audio_record(peer,'i'),struct.pack('<HHB',token,1,2))
        microphone=next(s for s in self.audio_streams if s.kind=='microphone')
        self.assertEqual(microphone.written,[b'\x00\x7d'*120])
        self.send(peer,'K',b'\x01ctrl');self.wait_audio(lambda:('key','ctrl',True) in self.backend.events)
        self.send(peer,'U',b'\x00');self.send(peer,'u',struct.pack('<HHB',token,1,0))
        self.assertEqual(self.audio_record(peer,'i'),struct.pack('<HHB',token,1,0))
        owner.request_close();self.stopped(thread)
        self.assertEqual(result,[True]);self.assertTrue(owner.cleanup_complete)
        self.assertTrue(all(s.closed for s in self.audio_streams));self.assertIn(('key','ctrl',False),self.backend.events)

    def test_failed_audio_cleanup_releases_keys_but_retains_controller_until_retry(self):
        owner,thread,peer,result,token=self.start_audio()
        self.send(peer,'K',b'\x01ctrl');self.wait_audio(lambda:('key','ctrl',True) in self.backend.events)
        monitor=next(s for s in self.audio_streams if s.kind=='monitor');monitor.fail_close=True
        owner.request_close();self.stopped(thread)
        self.assertFalse(owner.cleanup_complete);self.assertIn(('key','ctrl',False),self.backend.events)
        other=object();self.assertFalse(self.controller.claim(other))
        monitor.fail_close=False;self.assertTrue(owner.retry_cleanup());self.assertTrue(self.controller.claim(other))

    def test_audio_drops_on_real_send_lock_pressure_without_corrupting_framing(self):
        rows=[]
        owner,thread,peer,result,token=self.start_audio(media_observer=rows.append);self.send(peer,'U',b'\x01')
        self.wait_audio(lambda:owner._audio.snapshot()['playback'])
        with owner._send_lock:
            self.audio_streams[0].blocks.put(bytes(480))
            self.wait_audio(lambda:owner._audio.snapshot()['down_drops']==1)
        self.audio_streams[0].blocks.put(bytes(480))
        self.assertEqual(self.audio_record(peer,'S'),b'\xf0\x00'+bytes([128])*240)
        owner.request_close();self.stopped(thread);self.assertEqual(result,[True])
        self.assertEqual(sum(row['audio_lock_refusals'] for row in rows),1)
        self.assertGreaterEqual(sum(row['audio_lock_us'] for row in rows),10000)
        self.assertEqual(rows[-1]['audio']['send_drop_samples'],240)


if __name__=='__main__':
    unittest.main()
