import queue
import struct
import threading
import time
import unittest
from unittest.mock import patch
from csos_host import protocol
from csos_host.pulse_audio import PulseError
try:
    from csos_host.audio_session import AudioSession
except ImportError:
    AudioSession=None


class Stream:
    """PCM OS boundary only; real session/codec/framing/threads/generations run."""
    def __init__(self, kind, token=0, epoch=0):
        self.kind,self.token,self.epoch=kind,token,epoch
        self.blocks=queue.Queue();self.written=[];self.started=False;self.closed=False
        self.pulse_ready=False;self.fail_write=False;self.fail_close=False
        self.dropped_blocks=0
        self.probing=threading.Event();self.pulse_observed=threading.Event();self.probe_gate=None;self.fail_read=False
    def start(self):self.started=True;return True
    def read(self):
        if self.fail_read:raise PulseError('Controlled monitor failure')
        try:return self.blocks.get(timeout=.01)
        except queue.Empty:return None
    def write(self, pcm):
        if self.fail_write:raise PulseError('Controlled microphone failure')
        self.written.append(bytes(pcm));return True
    def ready(self):
        self.probing.set()
        if self.probe_gate:self.probe_gate.wait(2)
        if self.pulse_ready:self.pulse_observed.set()
        return self.pulse_ready
    def close(self):
        if self.fail_close:return False
        self.closed=True;return True


class AudioSessionTests(unittest.TestCase):
    def setUp(self):
        self.assertIsNotNone(AudioSession,'The paired media path needs a real session owner')
        self.context=protocol.RecordContext(0x12345678,63)
        self.sent=[];self.streams=[];self.failures=[]
        self.claimed=True;self.audio_writable=True;self.now=time.monotonic;self.on_stream=None
        self.owner=AudioSession(self.context,self.send,self.send_audio,lambda:self.claimed,
                                self.failures.append,stream_factory=self.stream,clock=lambda:self.now())
        self.addCleanup(self.cleanup)
    def send(self, data):
        header=protocol.parse_record_header(data[:8],'host',self.context)
        protocol.validate_record(header,data[8:],'host',self.context)
        self.sent.append((chr(header.kind),bytes(data[8:])))
    def send_audio(self, data):
        if not self.audio_writable:return False
        self.send(data);return True
    def stream(self, kind, token=0, epoch=0):
        result=Stream(kind,token,epoch)
        if self.on_stream:self.on_stream(result)
        self.streams.append(result);return result
    def cleanup(self):
        for stream in self.streams:
            stream.fail_close=False
            if stream.probe_gate:stream.probe_gate.set()
        self.assertTrue(self.owner.close(),'All audio worker/resource ownership must be resolved')
    def wait(self, predicate):
        deadline=time.monotonic()+3
        while not predicate() and time.monotonic()<deadline:time.sleep(.002)
        self.assertTrue(predicate(),f'Expected audio state did not occur: {self.owner.snapshot()}, failures:{self.failures}')
    def handle(self, kind, payload):
        header=protocol.parse_record_header(protocol.record_header(ord(kind),len(payload),'client',self.context),
                                            'client',self.context)
        return self.owner.handle(header,payload)
    def negotiate(self):
        self.handle('a',b'\x05');self.wait(lambda:self.owner.snapshot()['negotiated'])
        self.wait(lambda:any(kind=='a' for kind,payload in self.sent))
        version,rate,token=struct.unpack('<BHH',next(payload for kind,payload in self.sent if kind=='a'))
        self.assertEqual((version,rate),(5,12000));self.assertTrue(token)
        return token
    def capture(self, token, epoch=1, on=True):self.handle('u',struct.pack('<HHB',token,epoch,on))
    def mic(self, token, epoch, seq, encoded=255):self.handle('m',struct.pack('<HHI',token,epoch,seq)+bytes([encoded])*120)
    def feed(self, epoch):
        self.wait(lambda:any(s.kind=='microphone' and s.epoch==epoch for s in self.streams))
        return next(s for s in self.streams if s.kind=='microphone' and s.epoch==epoch)
    def statuses(self):return [struct.unpack('<HHB',p) for k,p in self.sent if k=='i']

    def test_idle_rejection_waiting_for_exclusive_claim_and_duplicate_profile(self):
        self.assertEqual(self.streams,[]);self.assertEqual(self.sent,[])
        self.handle('a',b'\x04')
        self.assertEqual(self.sent,[('a',b'\x05\xe0\x2e\x00\x00')]);self.assertEqual(self.streams,[])
        self.sent.clear();self.claimed=False;self.handle('a',b'\x05')
        self.assertFalse(self.owner.snapshot()['negotiated']);self.assertEqual(self.streams,[])
        self.claimed=True;token=self.negotiate()
        self.handle('a',b'\x05')
        self.assertEqual([p for k,p in self.sent if k=='a'],[struct.pack('<BHH',5,12000,token)]*2)

    def test_requested_pcm_and_pulse_ready_are_distinct_then_current_i2(self):
        token=self.negotiate();self.capture(token);stream=self.feed(1)
        self.assertIn((token,1,1),self.statuses())
        self.mic(token,1,0);self.wait(lambda:bool(stream.written))
        self.assertEqual(stream.written,[b'\x00\x7d'*120])
        self.assertFalse(self.owner.snapshot()['pcm_ready']);self.assertNotIn((token,1,2),self.statuses())
        stream.pulse_ready=True;self.assertTrue(stream.pulse_observed.wait(2));self.mic(token,1,1)
        self.wait(lambda:(token,1,2) in self.statuses())
        self.assertTrue(self.owner.snapshot()['pcm_ready'])

    def test_playback_mute_send_pressure_and_microphone_are_independent(self):
        token=self.negotiate();self.wait(lambda:any(s.kind=='monitor' for s in self.streams))
        monitor=next(s for s in self.streams if s.kind=='monitor')
        self.handle('U',b'\x01');monitor.blocks.put(bytes(480))
        self.wait(lambda:any(k=='S' for k,p in self.sent))
        self.assertIn(('S',b'\xf0\x00'+bytes([128])*240),self.sent)
        self.assertTrue(self.owner.snapshot()['active'])
        self.audio_writable=False;monitor.blocks.put(bytes(480))
        self.wait(lambda:self.owner.snapshot()['down_drops']==1)
        self.assertFalse(self.owner.snapshot()['active']);self.assertEqual(self.failures,[])
        self.handle('U',b'\x00');self.capture(token);mic=self.feed(1);self.mic(token,1,0)
        self.wait(lambda:bool(mic.written));self.assertFalse(self.owner.snapshot()['playback'])

    def test_stop_during_probe_clears_full_queue_and_stale_status_cannot_restart(self):
        token=self.negotiate();gate=threading.Event()
        def blocked(stream):
            if stream.kind=='microphone':stream.probe_gate=gate;stream.pulse_ready=True
        self.on_stream=blocked
        self.capture(token);stream=self.feed(1);self.assertTrue(stream.probing.wait(2))
        for seq in range(10):self.mic(token,1,seq)
        self.assertEqual(self.owner.snapshot()['drops'],2)
        self.capture(token,1,False);self.assertFalse(self.owner.snapshot()['wanted'])
        gate.set();self.wait(lambda:stream.closed)
        self.assertEqual(stream.written,[]);self.assertNotIn((token,1,2),self.statuses())
        self.wait(lambda:(token,1,0) in self.statuses())
        self.capture(token,1,True);self.mic(token,1,11)
        self.assertFalse(self.owner.snapshot()['wanted'])
        self.capture(token,2,True);next_stream=self.feed(2);self.mic(token,1,12);self.mic(token,2,0,0)
        self.wait(lambda:bool(next_stream.written));self.assertEqual(next_stream.written,[b'\x00\x83'*120])

    def test_wrong_token_duplicate_sequence_and_gaps_are_generation_bound(self):
        token=self.negotiate();self.capture(token);stream=self.feed(1)
        self.mic(token%65535+1,1,0);self.mic(token,1,1);self.mic(token,1,1);self.mic(token,1,3)
        self.wait(lambda:len(stream.written)==2)
        self.assertEqual(self.owner.snapshot()['gaps'],1)
        self.capture(token,2);new=self.feed(2);self.mic(token,1,4);self.mic(token,2,0)
        self.wait(lambda:len(new.written)==1);self.assertTrue(stream.closed)

    def test_epoch_exhaustion_cannot_wrap_and_replay_old_capture(self):
        token=self.negotiate();self.capture(token,65535);stream=self.feed(65535)
        self.capture(token,65535,False);self.wait(lambda:stream.closed)
        self.capture(token,1);self.mic(token,1,0)
        self.assertFalse(self.owner.snapshot()['wanted']);self.assertEqual(self.owner.snapshot()['epoch'],65535)

    def test_first_new_generation_packet_survives_the_previous_queue_wait(self):
        token=self.negotiate();self.capture(token);previous=self.feed(1)
        self.assertTrue(previous.probing.wait(2))
        for epoch in range(2,10):
            time.sleep(.002) # Let the old worker wait on its empty source queue.
            self.capture(token,epoch);self.mic(token,epoch,0)
            current=self.feed(epoch);self.wait(lambda:bool(current.written))
            self.assertEqual(current.written,[b'\x00\x7d'*120]);self.assertTrue(previous.closed)
            previous=current

    def test_stale_pcm_age_is_discarded_before_write_but_current_packets_continue(self):
        self.now=lambda:0.;token=self.negotiate();gate=threading.Event()
        def blocked(stream):
            if stream.kind=='microphone':stream.probe_gate=gate
        self.on_stream=blocked;self.capture(token);stream=self.feed(1)
        self.assertTrue(stream.probing.wait(2));self.mic(token,1,0)
        self.now=lambda:.121;gate.set();self.wait(lambda:self.owner.snapshot()['drops']==1)
        self.assertEqual(stream.written,[])
        self.mic(token,1,1);self.wait(lambda:bool(stream.written))
        self.assertEqual(stream.written,[b'\x00\x7d'*120])

    def test_current_microphone_failure_sends_i3_and_keeps_playback_owner(self):
        token=self.negotiate();self.capture(token);stream=self.feed(1);stream.fail_write=True
        self.mic(token,1,0);self.wait(lambda:(token,1,3) in self.statuses())
        self.assertFalse(self.owner.snapshot()['wanted']);self.assertFalse(self.owner.snapshot()['pcm_ready'])
        self.assertEqual(self.failures,[]);self.assertTrue(self.owner.snapshot()['negotiated'])

    def test_source_monitor_backlog_loss_remains_visible_in_session_counters(self):
        self.negotiate();self.wait(lambda:any(s.kind=='monitor' for s in self.streams))
        monitor=next(s for s in self.streams if s.kind=='monitor')
        self.handle('U',b'\1');monitor.dropped_blocks=3;monitor.blocks.put(bytes(480))
        self.wait(lambda:self.owner.snapshot()['down']==240)
        self.assertEqual(self.owner.snapshot()['down_drops'],3)

    def test_monitor_backlog_and_send_refusal_have_distinct_sample_counts(self):
        self.negotiate();self.wait(lambda:any(s.kind=='monitor' for s in self.streams))
        monitor=next(s for s in self.streams if s.kind=='monitor')
        self.handle('U',b'\1');self.audio_writable=False
        monitor.dropped_blocks=3;monitor.blocks.put(bytes(480))
        self.wait(lambda:self.owner.snapshot()['down_drops']==4)
        row=self.owner.snapshot()
        self.assertEqual((row['monitor_drop_blocks'],row['send_drop_blocks']),(3,1))
        self.assertEqual((row['monitor_drop_samples'],row['send_drop_samples']),(720,240))
        self.audio_writable=True;monitor.blocks.put(bytes(480))
        self.wait(lambda:self.owner.snapshot()['down']==240)
        row=self.owner.snapshot()
        self.assertEqual((row['monitor_drop_blocks'],row['send_drop_blocks'],row['down_drops']),(3,1,4))
        self.handle('U',b'\0');monitor.dropped_blocks=5;monitor.blocks.put(bytes(480))
        self.wait(lambda:self.owner.snapshot()['down_drops']==6)
        self.assertEqual(self.owner.snapshot()['send_drop_blocks'],1)

    def test_monitor_cleanup_failure_does_not_hide_unexpected_read_error(self):
        def prepare(stream):
            stream.fail_close=True
            def fail():raise RuntimeError('Unexpected monitor read error')
            stream.read=fail
        self.on_stream=prepare
        self.owner._run(self.owner._output)
        self.assertTrue(any(isinstance(error,RuntimeError) and str(error)=='Unexpected monitor read error'
                            for error in self.failures),self.failures)
        self.assertTrue(any(isinstance(error,PulseError) for error in self.failures))
        self.assertIsNotNone(self.owner._monitor,'Failed cleanup must retain the stream for retry')

    def test_failed_pcm_cleanup_retains_owner_and_prevents_reuse_until_retry(self):
        self.negotiate();self.wait(lambda:any(s.kind=='monitor' for s in self.streams))
        stream=next(s for s in self.streams if s.kind=='monitor');stream.fail_close=True
        self.assertFalse(self.owner.close());self.assertFalse(stream.closed)
        self.assertFalse(self.handle('a',b'\x05'));stream.fail_close=False
        self.assertTrue(self.owner.close());self.assertTrue(stream.closed)

    def test_partial_worker_start_failure_retains_the_started_worker_until_close(self):
        class FailInput(threading.Thread):
            def start(self):
                if self.name=='csos-audio-input':raise RuntimeError('Controlled thread allocation failure')
                return super().start()
        with patch('csos_host.audio_session.Thread',FailInput):
            with self.assertRaisesRegex(RuntimeError,'allocation failure'):self.handle('a',b'\x05')
        self.assertTrue(self.owner.close());self.assertFalse(self.owner.snapshot()['negotiated'])
        self.assertTrue(all(s.closed for s in self.streams))
