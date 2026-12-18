import json
import subprocess
import unittest
from contextlib import ExitStack
from types import SimpleNamespace
from unittest.mock import patch
try:
    from csos_host.pulse_audio import PulseStream, PulseError
except ImportError:
    PulseStream = PulseError = None


class Pipe:
    def __init__(self, fd):
        self.fd=fd; self.closed=False; self.fail_close=False
    def fileno(self): return self.fd
    def close(self):
        if self.fail_close: raise OSError('controlled close failure')
        self.closed=True


class Child:
    def __init__(self):
        self.stdin=Pipe(41); self.stdout=Pipe(42); self.pid=1234
        self.exited=False; self.fail_wait=False; self.ignore_term=False; self.fail_kill=False
        self.command=None
    def poll(self): return 0 if self.exited else None
    def terminate(self):
        if not self.ignore_term:self.exited=True
    def kill(self):
        if self.fail_kill:raise OSError('controlled kill failure')
        self.exited=True
    def wait(self, timeout):
        if self.fail_wait or not self.exited:raise subprocess.TimeoutExpired('controlled child',timeout)
        return 0


class Platform:
    """Only process/pipe OS seams; production buffering/readiness/cleanup run."""
    def __init__(self):
        self.child=Child(); self.spawned=[]; self.chunks=[]; self.written=bytearray()
        self.readable=self.writable=True; self.short_write=False; self.setup_error=False
        self.query=SimpleNamespace(returncode=0,stdout='[]')
    def spawn(self, command, **kwargs):
        self.spawned.append(tuple(command)); self.child.command=tuple(command)
        if kwargs['stdin']!=subprocess.PIPE:self.child.stdin=None
        if kwargs['stdout']!=subprocess.PIPE:self.child.stdout=None
        return self.child
    def nonblocking(self, fd, enabled):
        if self.setup_error:raise OSError('controlled setup failure')
    def select(self, readers, writers, errors, timeout):
        return (readers if self.readable else [],writers if self.writable else [],[])
    def read(self, fd, size):return self.chunks.pop(0)
    def write(self, fd, data):
        if not self.writable:raise BlockingIOError('controlled pipe pressure')
        count=1 if self.short_write else len(data);self.written.extend(data[:count]);return count
    def install(self, stack):
        for name, value in [('subprocess.Popen',self.spawn),('os.set_blocking',self.nonblocking),
                            ('select.select',self.select),('os.read',self.read),('os.write',self.write),
                            ('subprocess.run',lambda *a,**k:self.query)]:
            stack.enter_context(patch('csos_host.pulse_audio.'+name,value))


class PulseAudioTests(unittest.TestCase):
    def setUp(self):
        self.assertIsNotNone(PulseStream,'The source PCM streams need an explicit checked owner')
        self.stack=ExitStack();self.addCleanup(self.stack.close)
        self.platform=Platform();self.platform.install(self.stack)

    def test_idle_invalid_identity_and_fixed_source_streams(self):
        monitor=PulseStream('monitor')
        self.assertEqual(self.platform.spawned,[])
        self.assertTrue(monitor.start())
        self.assertIn('--device=csos_output.monitor',self.platform.child.command)
        self.assertIn('--rate=12000',self.platform.child.command)
        self.assertIn('--format=s16le',self.platform.child.command)
        self.assertTrue(monitor.close());self.assertTrue(monitor.close())
        self.assertFalse(monitor.start())
        self.platform.child=Child()
        mic=PulseStream('microphone',0x1234,2)
        self.assertTrue(mic.start())
        self.assertIn('--device=csos_mic_feed',self.platform.child.command)
        self.assertIn('--stream-name=CSOS_MIC_4660_2',self.platform.child.command)
        for args in [('unknown',),('microphone',0,2),('microphone',1,0),('microphone',65536,1),('monitor',1,1)]:
            with self.assertRaises(ValueError):PulseStream(*args)

    def test_split_pcm_and_whole_block_backlog_trim(self):
        stream=PulseStream('monitor');self.assertTrue(stream.start())
        self.platform.chunks=[b'a'*100,b'b'*380,b'c'*480+b'd'*480+b'e'*480+b'f'*480+b'g'*10]
        self.assertIsNone(stream.read())
        self.assertEqual(stream.read(),b'a'*100+b'b'*380)
        self.assertEqual(stream.read(),b'e'*480)
        self.assertEqual(stream.dropped_blocks,2)
        self.assertEqual(stream.read(),b'f'*480)
        self.platform.readable=False
        self.assertIsNone(stream.read())

    def test_eof_and_exited_child_cannot_be_pcm_success(self):
        for exited in (False,True):
            with self.subTest(exited=exited):
                self.platform.child=Child();stream=PulseStream('monitor');self.assertTrue(stream.start())
                self.platform.child.exited=exited;self.platform.chunks=[b'']
                with self.assertRaises(PulseError):stream.read()
                self.assertFalse(stream.start());self.assertTrue(stream.close())

    def test_microphone_pressure_preserves_pcm_and_short_write_faults(self):
        stream=PulseStream('microphone',1,2);self.assertTrue(stream.start())
        pcm=bytes(range(240));self.platform.writable=False
        self.assertFalse(stream.write(pcm));self.assertEqual(self.platform.written,b'')
        self.platform.writable=True;self.assertTrue(stream.write(pcm))
        self.assertEqual(self.platform.written,pcm)
        with self.assertRaises(ValueError):stream.write(b'bad')
        self.platform.short_write=True
        with self.assertRaises(PulseError):stream.write(pcm)
        with self.assertRaises(PulseError):stream.write(pcm)
        self.assertTrue(stream.close())

    def test_ready_requires_live_matching_pid_and_stream_name(self):
        stream=PulseStream('microphone',1,2);self.assertTrue(stream.start())
        def result(name, pid):return json.dumps([{'properties':{'media.name':name,'application.process.id':pid}}])
        for output,expected in [(result('CSOS_MIC_1_2','1234'),True),
                                (result('CSOS_MIC_1_2','1235'),False),(result('CSOS_MIC_1_3','1234'),False),
                                ('{}',False),('[null]',False),('invalid',False),
                                ('[{"properties":null}]',False)]:
            self.platform.query.stdout=output;self.assertEqual(stream.ready(),expected)
        self.platform.query.returncode=1;self.assertFalse(stream.ready())
        self.platform.query.returncode=0;self.platform.query.stdout=result('CSOS_MIC_1_2','1234')
        self.platform.child.exited=True;self.assertFalse(stream.ready())

    def test_microphone_write_cannot_wait_on_pipe_readiness_while_stop_is_serialized(self):
        stream=PulseStream('microphone',1,2);self.assertTrue(stream.start())
        def delayed(*args):raise TimeoutError('controlled readiness wait would stall capture stop')
        with patch('csos_host.pulse_audio.select.select',delayed):
            self.assertTrue(stream.write(bytes(240)))
        self.assertEqual(self.platform.written,bytes(240));self.assertTrue(stream.close())

    def test_query_errors_do_not_report_ready_or_destroy_owned_stream(self):
        stream=PulseStream('microphone',1,2);self.assertTrue(stream.start())
        for error in (OSError('controlled probe error'),subprocess.TimeoutExpired('pactl',.5)):
            with patch('csos_host.pulse_audio.subprocess.run',side_effect=error):self.assertFalse(stream.ready())
        self.assertTrue(stream.write(bytes(240)));self.assertTrue(stream.close())

    def test_child_exit_during_probe_cannot_report_ready(self):
        stream=PulseStream('microphone',1,2);self.assertTrue(stream.start())
        def exited(*args,**kwargs):
            self.platform.child.exited=True
            return SimpleNamespace(returncode=0,stdout='[{"properties":{"media.name":"CSOS_MIC_1_2","application.process.id":"1234"}}]')
        with patch('csos_host.pulse_audio.subprocess.run',exited):self.assertFalse(stream.ready())
        self.assertTrue(stream.close())

    def test_partial_start_keeps_child_until_checked_cleanup(self):
        self.platform.setup_error=True
        stream=PulseStream('monitor');self.assertFalse(stream.start())
        self.platform.child.ignore_term=True;self.platform.child.fail_kill=True
        self.assertFalse(stream.close());self.assertFalse(stream.start())
        self.assertFalse(self.platform.child.stdout.closed)
        self.platform.child.fail_kill=False
        self.assertTrue(stream.close());self.assertTrue(self.platform.child.stdout.closed)

    def test_failed_wait_and_pipe_close_retain_owner_for_retry(self):
        stream=PulseStream('microphone',1,2);self.assertTrue(stream.start())
        self.platform.child.fail_wait=True
        self.assertFalse(stream.close());self.assertFalse(self.platform.child.stdin.closed)
        self.platform.child.fail_wait=False;self.platform.child.stdin.fail_close=True
        self.assertFalse(stream.close());self.assertFalse(stream.start())
        self.platform.child.stdin.fail_close=False
        self.assertTrue(stream.close());self.assertTrue(self.platform.child.stdin.closed)

    def test_spawn_failure_and_wrong_direction_never_open_replacements(self):
        with patch('csos_host.pulse_audio.subprocess.Popen',side_effect=OSError('controlled spawn error')):
            stream=PulseStream('monitor');self.assertFalse(stream.start());self.assertTrue(stream.close())
        monitor=PulseStream('monitor');self.assertTrue(monitor.start())
        with self.assertRaises(ValueError):monitor.write(bytes(240))
        self.assertFalse(monitor.ready());self.assertTrue(monitor.close())
        self.platform.child=Child();mic=PulseStream('microphone',1,2);self.assertTrue(mic.start())
        with self.assertRaises(ValueError):mic.read()
        self.assertTrue(mic.close())
