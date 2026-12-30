import hmac
import json
from pathlib import Path
import socket
import struct
import tempfile
import threading
import time
import unittest
from unittest.mock import patch
import io
from PIL import Image,ImageDraw
from csos_host import protocol
from runtime_test import Capture
from input_test import Backend
from audio_session_test import Stream
try:
    from csos_host.server import DesktopServer, HostConfig, load_config
except ImportError:
    DesktopServer = HostConfig = load_config = None


class Input(Backend):
    def __init__(self):
        super().__init__(); self.position=(160,120); self.closed=False; self.fail_close=False

    def close(self):
        if self.fail_close: return False
        self.closed=True; return True


class Acquisition(Capture):
    def __init__(self): super().__init__(); self.grabs=0

    def grab(self, region):
        self.grabs+=1; return super().grab(region)


class ServerTests(unittest.TestCase):
    def setUp(self):
        self.assertIsNotNone(DesktopServer,'The Linux entrypoint must bind actual availability and runtime')
        self.backend=Input(); self.captures=[]; self.calls=[]; self.services=[]; self.audio_streams=[]
        self.config=HostConfig.from_dict({'version':1,'display':':77','desktop_pin':'fixture-only'})

    def tearDown(self):
        for stream in self.audio_streams:stream.fail_close=False
        for server,thread,result in self.services:
            server.request_close(); thread.join(3)
            self.assertFalse(thread.is_alive(),'Service must cancel handshakes and join workers')
            self.backend.fail_key_release=self.backend.fail_close=False
            for capture in self.captures: capture.fail_close=False
            server.retry_cleanup()

    def capture(self, display):
        self.calls.append(('capture',display)); result=Acquisition(); self.captures.append(result); return result

    def input(self, display):
        self.calls.append(('input',display)); return self.backend

    def start(self, *, capture=None, input=None, **audio):
        server=DesktopServer(self.config,capture_factory=capture or self.capture,input_factory=input or self.input,**audio)
        listener=socket.create_server(('127.0.0.1',0)); self.addCleanup(listener.close)
        address=listener.getsockname(); result=[]
        thread=threading.Thread(target=lambda:result.append(server.run(listener)))
        self.services.append((server,thread,result)); thread.start()
        return server,thread,result,address

    def test_accepted_connection_disables_nagle_before_authentication(self):
        options=[]
        original=socket.socket.setsockopt
        def observe(peer,level,option,value):
            if level==socket.IPPROTO_TCP and option==socket.TCP_NODELAY:
                options.append((peer.getsockname(),value))
            return original(peer,level,option,value)
        with patch.object(socket.socket,'setsockopt',observe):
            server,thread,result,address=self.start()
            peer=self.connect(address)
            self.auth(peer,role=0)
            self.assertIn((address,1),options)
            self.stop(server,thread)

    def test_refused_latency_option_closes_only_the_accepted_connection(self):
        refused=[]
        original=socket.socket.setsockopt
        def reject_once(peer,level,option,value):
            if level==socket.IPPROTO_TCP and option==socket.TCP_NODELAY and not refused:
                refused.append(peer)
                raise OSError('injected option failure')
            return original(peer,level,option,value)
        with patch.object(socket.socket,'setsockopt',reject_once):
            server,thread,result,address=self.start()
            self.connect(address)
            for _ in range(100):
                if refused and refused[0].fileno()==-1:break
                time.sleep(.005)
            self.assertTrue(refused)
            self.assertEqual(refused[0].fileno(),-1,'Accepted socket must not leak on option failure')
            self.assertIsNone(server.failure)
            self.auth(self.connect(address),role=0)
            self.stop(server,thread)

    def connect(self, address):
        peer=socket.create_connection(address,timeout=3); self.addCleanup(peer.close); return peer

    def exact(self, peer, size):
        result=b''
        while len(result)<size:
            data=peer.recv(size-len(result)); self.assertTrue(data,'Unexpected handshake/record EOF'); result+=data
        return result

    def auth(self, peer, role=1, capabilities=15):
        hello=self.exact(peer,29); self.assertEqual(hello[:5],b'CSOS\1')
        self.assertEqual(struct.unpack_from('<I',hello,25)[0],191 | protocol.CAP_PACKED_LOSSLESS)
        requested=capabilities if role else 0
        prefix=b'CSOC\1'+struct.pack('<BHHIII',role,320,240,8192 if role else 16384,requested,7)
        peer.sendall(prefix+hmac.digest(b'fixture-only',hello+prefix,'sha256'))
        raw=self.exact(peer,8); self.assertEqual(raw[:2],b'O\0')
        body=self.exact(peer,struct.unpack_from('<H',raw,2)[0])
        self.assertEqual(struct.unpack_from('<BHHII',body),(role,320,240,requested,7))
        return protocol.RecordContext(struct.unpack_from('<I',hello,5)[0],requested)

    def frame(self, peer, context, records=False):
        parts=[]
        while True:
            header=protocol.parse_record_header(self.exact(peer,8),'host',context)
            data=self.exact(peer,header.size); protocol.validate_record(header,data,'host',context)
            if header.kind==ord('F'):
                frame=struct.unpack_from('<I',data)[0]
                return (frame,parts) if records else frame
            self.assertEqual(header.kind,ord('T'))
            parts.append(data)

    def stop(self, server, thread):
        server.request_close(); thread.join(3); self.assertFalse(thread.is_alive())

    def audio_stream(self, kind, token=0, epoch=0):
        stream=Stream(kind,token,epoch);stream.pulse_ready=True;self.audio_streams.append(stream);return stream

    def command(self, peer, context, kind, payload=b''):
        peer.sendall(protocol.record_header(ord(kind),len(payload),'client',context)+payload)

    def audio_record(self, peer, context, expected):
        deadline=time.monotonic()+3
        while time.monotonic()<deadline:
            peer.settimeout(max(.001,deadline-time.monotonic()))
            header=protocol.parse_record_header(self.exact(peer,8),'host',context)
            data=self.exact(peer,header.size);protocol.validate_record(header,data,'host',context)
            if chr(header.kind)==expected:peer.settimeout(3);return data
            if header.kind==ord('F'):self.command(peer,context,'A',data[:4])
        self.fail('Expected paired media record before deadline')

    def audio_client(self, address):
        peer=self.connect(address);context=self.auth(peer,capabilities=63)
        frame=self.frame(peer,context);self.command(peer,context,'A',struct.pack('<I',frame))
        self.command(peer,context,'a',b'\x05')
        return peer,context

    def test_exclusive_audio_handover_waits_for_actual_held_release_and_old_pcm_cleanup(self):
        server,thread,result,address=self.start(audio_stream_factory=self.audio_stream)
        first,one=self.audio_client(address);self.audio_record(first,one,'a')
        pressed=threading.Event();release_started=threading.Event();permit=threading.Event()
        def held(name, down):
            if name=='ctrl' and down:pressed.set()
            if name=='ctrl' and not down:
                release_started.set()
                if not permit.wait(2):raise TimeoutError('Controlled held-release barrier')
        self.backend.on_key=held
        self.command(first,one,'K',b'\1ctrl');self.assertTrue(pressed.wait(2))
        try:
            second,two=self.audio_client(address)
            self.assertTrue(release_started.wait(2))
            self.assertFalse(server._controller.claim(object()))
            self.assertTrue(all(s.closed for s in self.audio_streams))
            second.settimeout(.05)
            with self.assertRaises(TimeoutError):second.recv(8)
        finally:permit.set()
        second.settimeout(3)
        version,rate,token=struct.unpack('<BHH',self.audio_record(second,two,'a'))
        self.assertEqual((version,rate),(5,12000));self.assertTrue(token)
        self.assertIn(('key','ctrl',False),self.backend.events);self.assertTrue(self.captures[0].closed)
        self.assertEqual(self.audio_record(first,one,'X'),b'\2')
        self.stop(server,thread);self.assertEqual(result,[True]);self.assertTrue(server.cleanup_complete)

    def test_failed_old_media_cleanup_cannot_activate_replacement(self):
        server,thread,result,address=self.start(audio_stream_factory=self.audio_stream)
        first,one=self.audio_client(address);self.audio_record(first,one,'a')
        deadline=time.monotonic()+2
        while not self.audio_streams and time.monotonic()<deadline:time.sleep(.002)
        self.assertTrue(self.audio_streams);self.audio_streams[0].fail_close=True
        second,two=self.audio_client(address)
        thread.join(3);self.assertFalse(thread.is_alive())
        self.assertFalse(server.cleanup_complete);self.assertEqual(len(self.audio_streams),1)
        self.audio_streams[0].fail_close=False;self.assertTrue(server.retry_cleanup())

    def test_audio_handover_also_closes_an_existing_input_controller_without_audio(self):
        server,thread,result,address=self.start(audio_stream_factory=self.audio_stream)
        first=self.connect(address);one=self.auth(first)
        frame=self.frame(first,one);self.command(first,one,'A',struct.pack('<I',frame))
        pressed=threading.Event()
        self.backend.on_key=lambda name,down:pressed.set() if name=='ctrl' and down else None
        self.command(first,one,'K',b'\1ctrl');self.assertTrue(pressed.wait(2))
        second,two=self.audio_client(address);self.audio_record(second,two,'a')
        self.assertIn(('key','ctrl',False),self.backend.events)
        self.assertTrue(self.captures[0].closed)
        self.assertEqual(self.audio_record(first,one,'X'),b'\2')
        self.stop(server,thread);self.assertEqual(result,[True])

    def test_fresh_validated_config_has_source_defaults_and_redacts_pin(self):
        self.assertEqual((self.config.display,self.config.fps,self.config.stretch),(':77',5,True))
        self.assertNotIn('fixture-only',repr(self.config))
        with tempfile.TemporaryDirectory() as directory:
            path=Path(directory)/'host.json'
            path.write_text(json.dumps({'version':1,'display':':99','desktop_pin':'new-only','fps':0,'stretch':False}))
            loaded=load_config(path); self.assertEqual((loaded.display,loaded.fps,loaded.stretch),(':99',0,False))
        self.assertEqual(self.calls,[])

    def test_existing_optional_marker_choices_are_explicit_fresh_boolean_config(self):
        base={'version':1,'display':':77','desktop_pin':'fixture-only'}
        default=HostConfig.from_dict(base)
        self.assertFalse(default.regional_video);self.assertFalse(default.adaptive_rectangles)
        self.assertFalse(default.media_telemetry)
        self.assertTrue(HostConfig.from_dict({**base,'media_telemetry':True}).media_telemetry)
        selected=HostConfig.from_dict({**base,'regional_video':True,'adaptive_rectangles':True})
        self.assertTrue(selected.regional_video and selected.adaptive_rectangles)
        self.assertTrue(HostConfig.from_dict({**base,'adaptive_rectangles':True}).adaptive_rectangles)
        for field in ('regional_video','adaptive_rectangles','media_telemetry'):
            for value in (0,1,'true',None):
                with self.subTest(field=field,value=value),self.assertRaises(ValueError):HostConfig.from_dict({**base,field:value})
        self.assertEqual(self.calls,[])

    def test_real_configured_service_uses_regional_quality_for_repeated_local_motion(self):
        self.config=HostConfig(':77','fixture-only',fps=30,regional_video=True,adaptive_rectangles=True)
        server,thread,result,address=self.start();peer=self.connect(address);context=self.auth(peer)
        frame,parts=self.frame(peer,context,records=True)
        high=Image.open(io.BytesIO(parts[0][12:])).quantization
        peer.sendall(protocol.record_header(ord('A'),4,'client',context)+struct.pack('<I',frame))
        for value in (50,90):
            image=self.captures[0].image.copy();ImageDraw.Draw(image).rectangle((0,0,159,63),fill=(value,70,100))
            self.captures[0].image=image
            frame,parts=self.frame(peer,context,records=True)
            peer.sendall(protocol.record_header(ord('A'),4,'client',context)+struct.pack('<I',frame))
        self.assertTrue(any(Image.open(io.BytesIO(part[12:])).quantization!=high for part in parts))
        self.stop(server,thread);self.assertEqual(result,[True]);self.assertTrue(server.cleanup_complete)

    def test_invalid_or_old_config_is_rejected_before_resource_initialization(self):
        base={'version':1,'display':':77','desktop_pin':'fixture-only'}
        for value in (None,[],{'username':'old','password':'old','cxl_pin':'old'},
                      {**base,'version':True},{**base,'version':2},{**base,'display':''},
                      {**base,'desktop_pin':''},{**base,'desktop_pin':'a\nsecret'},
                      {**base,'fps':True},{**base,'fps':255},{**base,'stretch':1},{**base,'typo':1}):
            with self.subTest(value=value), self.assertRaises(ValueError): HostConfig.from_dict(value)
        self.assertEqual(self.calls,[])

    def test_real_probe_inspects_metadata_without_capture_or_input_producer(self):
        server,thread,result,address=self.start(); peer=self.connect(address)
        self.auth(peer,0); peer.close(); self.stop(server,thread)
        self.assertEqual(result,[True]); self.assertTrue(server.cleanup_complete)
        self.assertEqual(self.backend.events,[]); self.assertTrue(self.backend.closed)
        self.assertEqual(len(self.captures),1); self.assertEqual(self.captures[0].grabs,0)
        self.assertTrue(self.captures[0].closed)

    def test_authenticated_p_alone_renews_presence_and_stop_revokes_before_failed_cleanup(self):
        from csos_host import presence
        with tempfile.TemporaryDirectory() as directory, patch.object(presence, '_process_start', return_value='12345'):
            path = Path(directory) / 'lease.json'
            server,thread,result,address = self.start(presence_factory=lambda: presence.Lease(path))
            probe = self.connect(address)
            self.auth(probe, 0)
            self.assertFalse(path.exists())
            probe.close()
            failed = self.connect(address)
            self.exact(failed, 29)
            prefix = b'CSOC\1' + struct.pack('<BHHIII', 1, 320, 240, 8192, 15, 7)
            failed.sendall(prefix + bytes(32))
            self.assertEqual(self.exact(failed, 2), b'X\1')
            self.assertFalse(path.exists())
            failed.close()
            peer = self.connect(address)
            context = self.auth(peer)
            frame = self.frame(peer, context)
            self.command(peer, context, 'A', struct.pack('<I', frame))
            self.assertFalse(path.exists())
            self.command(peer, context, 'P')
            deadline = time.monotonic() + 2
            while not path.exists() and time.monotonic() < deadline:
                time.sleep(.002)
            self.assertTrue(path.exists())
            record = json.loads(path.read_text())
            self.assertEqual(record['source_start'], '12345')
            self.captures[-1].fail_close = True
            self.stop(server, thread)
            self.assertFalse(server.cleanup_complete)
            self.assertFalse(path.exists(), 'Presence outlived the closing session')
            self.captures[-1].fail_close = False
            self.assertTrue(server.retry_cleanup())

    def test_authenticated_presence_is_removed_on_peer_eof(self):
        from csos_host import presence
        with tempfile.TemporaryDirectory() as directory, patch.object(presence, '_process_start', return_value='12345'):
            path = Path(directory) / 'lease.json'
            server,thread,result,address = self.start(presence_factory=lambda: presence.Lease(path))
            peer = self.connect(address)
            context = self.auth(peer)
            self.frame(peer, context)
            self.command(peer, context, 'P')
            deadline = time.monotonic() + 2
            while not path.exists() and time.monotonic() < deadline:
                time.sleep(.002)
            self.assertTrue(path.exists())
            peer.close()
            deadline = time.monotonic() + 2
            while path.exists() and time.monotonic() < deadline:
                time.sleep(.002)
            self.assertFalse(path.exists())
            self.stop(server, thread)
            self.assertTrue(server.cleanup_complete)

    def test_actual_authenticated_desktop_frame_input_and_service_shutdown(self):
        pressed=threading.Event(); self.backend.on_key=lambda n,d: pressed.set() if d else None
        server,thread,result,address=self.start(); peer=self.connect(address); context=self.auth(peer)
        frame=self.frame(peer,context); self.assertEqual(frame,1)
        peer.sendall(protocol.record_header(ord('A'),4,'client',context)+struct.pack('<I',frame)+
                     protocol.record_header(ord('K'),5,'client',context)+b'\1ctrl')
        self.assertTrue(pressed.wait(2)); self.stop(server,thread)
        self.assertEqual(result,[True]); self.assertTrue(server.cleanup_complete)
        self.assertEqual(self.backend.events,[('key','ctrl',True),('key','ctrl',False)])
        self.assertTrue(self.backend.closed); self.assertGreater(self.captures[0].grabs,0)

    def test_unavailable_capture_sends_early_x5_and_never_opens_runtime(self):
        def absent(display): raise OSError('Do not log private configuration')
        server,thread,result,address=self.start(capture=absent)
        peer=self.connect(address); self.assertEqual(self.exact(peer,2),b'X\5')
        self.assertEqual(peer.recv(1),b''); self.stop(server,thread)
        self.assertEqual(result,[True]); self.assertEqual(self.backend.events,[])

    def test_missing_input_fails_service_and_closes_listener_before_accept(self):
        def absent(display): raise OSError('Do not log private configuration')
        server,thread,result,address=self.start(input=absent); thread.join(3)
        self.assertFalse(thread.is_alive()); self.assertEqual(result,[False])
        self.assertEqual(server.failure,'startup:OSError'); self.assertTrue(server.cleanup_complete)
        self.assertEqual(self.captures,[])

    def test_service_close_cancels_pending_hmac_handshake_and_joins_worker(self):
        server,thread,result,address=self.start(); peer=self.connect(address)
        self.assertEqual(self.exact(peer,29)[:5],b'CSOS\1')
        self.stop(server,thread); self.assertEqual(result,[True]); self.assertTrue(server.cleanup_complete)
        self.assertTrue(self.captures[0].closed); self.assertTrue(self.backend.closed)

    def test_service_close_cancels_an_accepted_probe_waiting_for_client_eof(self):
        server,thread,result,address=self.start(); peer=self.connect(address); self.auth(peer,0)
        self.stop(server,thread); self.assertEqual(result,[True]); self.assertTrue(server.cleanup_complete)
        self.assertEqual(self.captures[0].grabs,0)

    def test_two_real_clients_share_one_controller_and_denial_keeps_owner_active(self):
        pressed=threading.Event(); self.backend.on_key=lambda n,d: pressed.set() if d else None
        server,thread,result,address=self.start()
        first=self.connect(address); one=self.auth(first); self.frame(first,one)
        second=self.connect(address); two=self.auth(second); self.frame(second,two)
        first.sendall(protocol.record_header(ord('K'),6,'client',one)+b'\1shift')
        self.assertTrue(pressed.wait(2)); pressed.clear()
        second.sendall(protocol.record_header(ord('K'),2,'client',two)+b'\1a')
        while True:
            header=protocol.parse_record_header(self.exact(second,8),'host',two)
            payload=self.exact(second,header.size)
            if header.kind==ord('X'): break
        self.assertEqual(payload,b'\4')
        first.sendall(protocol.record_header(ord('K'),2,'client',one)+b'\1b')
        self.assertTrue(pressed.wait(2)); self.stop(server,thread)
        self.assertEqual(result,[True]); self.assertNotIn(('key','a',True),self.backend.events)
        self.assertIn(('key','b',False),self.backend.events)
        self.assertEqual(self.calls.count(('input',':77')),1)

    def test_failed_monitor_metadata_never_fabricates_ready_or_starts_capture(self):
        class NoMonitor(Acquisition):
            def monitors(self): raise OSError('Display unavailable')
        absent=NoMonitor()
        server,thread,result,address=self.start(capture=lambda display:absent)
        peer=self.connect(address); self.assertEqual(self.exact(peer,2),b'X\5')
        self.stop(server,thread)
        self.assertEqual(result,[True]); self.assertEqual(absent.grabs,0); self.assertTrue(absent.closed)

    def test_duplicate_configuration_fields_are_rejected(self):
        with tempfile.TemporaryDirectory() as directory:
            path=Path(directory)/'host.json'
            path.write_text('{"version":1,"display":":77","desktop_pin":"first","desktop_pin":"second"}')
            with self.assertRaises(ValueError): load_config(path)

    def test_cancel_before_start_opens_no_display_and_closes_only_the_given_listener(self):
        server=DesktopServer(self.config,capture_factory=self.capture,input_factory=self.input)
        server.request_close()
        listener=socket.create_server(('127.0.0.1',0)); self.addCleanup(listener.close)
        self.assertTrue(server.run(listener)); self.assertEqual(self.calls,[])
        self.assertTrue(server.cleanup_complete); self.assertEqual(listener.fileno(),-1)

    def test_failed_runtime_release_prevents_shared_input_close_until_retry(self):
        pressed=threading.Event(); self.backend.on_key=lambda n,d: pressed.set() if d else None
        server,thread,result,address=self.start(); peer=self.connect(address); context=self.auth(peer)
        self.frame(peer,context)
        peer.sendall(protocol.record_header(ord('K'),6,'client',context)+b'\1shift')
        self.assertTrue(pressed.wait(2)); self.backend.fail_key_release=True
        self.stop(server,thread); self.assertEqual(result,[False]); self.assertFalse(server.cleanup_complete)
        self.assertFalse(self.backend.closed); self.assertFalse(server.retry_cleanup())
        self.backend.fail_key_release=False; self.assertTrue(server.retry_cleanup())
        self.assertTrue(server.cleanup_complete); self.assertTrue(self.backend.closed)

    def test_failed_probe_capture_and_shared_backend_close_remain_owned_for_retry(self):
        server,thread,result,address=self.start(); peer=self.connect(address); self.auth(peer,0)
        self.captures[0].fail_close=self.backend.fail_close=True
        peer.close(); self.stop(server,thread)
        self.assertEqual(result,[False]); self.assertFalse(server.cleanup_complete)
        self.assertFalse(self.backend.closed)
        self.captures[0].fail_close=self.backend.fail_close=False
        self.assertTrue(server.retry_cleanup()); self.assertTrue(self.backend.closed)


if __name__=='__main__': unittest.main()
