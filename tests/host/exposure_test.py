"""Persistent source pause/resume policy through real files and native IO seams."""
from contextlib import contextmanager, redirect_stdout, redirect_stderr
import http.client
import io
import json
import os
from pathlib import Path
import subprocess
import stat
import sys
import tempfile
from threading import Event, Lock, Thread
from types import SimpleNamespace
import unittest
from unittest.mock import patch

from csos_host import exposure, provision


class Forwarder:
    def __init__(self, pid):
        self.pid = pid
        self.returncode = None
        self.stall = False
        self.terminations = self.kills = 0
    def poll(self): return self.returncode
    def terminate(self): self.terminations += 1
    def kill(self): self.kills += 1
    def wait(self, *, timeout):
        if self.stall: raise subprocess.TimeoutExpired(['fixture-forwarder'], timeout)
        if self.returncode is None: self.returncode = 0
        return self.returncode


class ExposureTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name) / 'state'
        provision.provision(self.root, {'CSOS_BRIDGE_USER': 'fixture-user', 'CSOS_BRIDGE_PASSWORD': 'fixture-basic',
            'CSOS_CXL_PIN': 'fixture-pin', 'CSOS_GH_TOKEN': 'fixture-management',
            'CSOS_GH_TOKEN_EXPIRES': '2099-12-02', 'CODESPACE_NAME': 'fixture-personal-space'})
        self.run_state = self.root.parent / 'runtime'; self.run_state.mkdir(mode=0o700)
        self.config = self.run_state / 'supervisord.conf'
        self.keeper = exposure.Keeper(self.root, self.config)
        self.events = []
        self.bridge_state = 'STOPPED'
        self.cloud_fails = False
        self.stop_succeeds = False
        self.probe_exit = 0
        self.cloud_visibility = 'private'
        self.ignore_visibility = False
        self.dependency_pid = 101
        self.after_preflight = None
        self.registered = True
        self.forwarders = []
        self.forwarder_exit = None
        self.parent_shutdown = False
        self.policy_at_stop = []
        runner = patch.object(exposure.subprocess, 'run', side_effect=self.run_child)
        runner.start(); self.addCleanup(runner.stop)
        network = patch.object(exposure.socket, 'create_connection', side_effect=self.connect_socket)
        network.start(); self.addCleanup(network.stop)
        environment = patch.dict(os.environ, {'GH_TOKEN': 'fixture-inherited', 'GH_HOST': 'unrelated.example',
            'GH_DEBUG': 'api', 'DEBUG': '1', 'OPERATOR_FIXTURE': 'preserve'}, clear=True)
        environment.start(); self.addCleanup(environment.stop)
        if os.name != 'posix':
            mutex = Lock()
            @contextmanager
            def os_lock(state):
                with mutex:
                    yield
            locking = patch.object(exposure, '_lock', os_lock)
            locking.start(); self.addCleanup(locking.stop)

    def policy(self):
        return provision.load_role(self.root, 'exposure.json')

    def connect_socket(self, address, *, timeout):
        if address == ('127.0.0.1', 8089):
            raise ConnectionRefusedError()
        self.assertEqual(address, ('127.0.0.1', 5901))
        class Greeting:
            pending = b'CSOS\1'
            def __enter__(self): return self
            def __exit__(self, *error): pass
            def settimeout(self, value): pass
            def recv(self, count):
                result, self.pending = self.pending[:count], self.pending[count:]
                return result
        return Greeting()

    def prepare_step(self):
        self.keeper.set_enabled(True)
        self.bridge_state = 'RUNNING'; self.stop_succeeds = True
        test = self
        class AuthConnection:
            def __init__(self, host, port, *, timeout):
                test.assertEqual((host, port, timeout), ('127.0.0.1', 8089, 3))
            def request(self, method, path, *, headers):
                test.assertEqual((method, path), ('GET', '/'))
                test.assertNotIn('Authorization', headers)
            def getresponse(self):
                self.status = 401 if test.bridge_state == 'RUNNING' else 500
                return self
            def getheader(self, name):
                test.assertEqual(name, 'Content-Length')
                return '0'
            def close(self): pass
        provider = patch.object(http.client, 'HTTPConnection', AuthConnection)
        provider.start(); self.addCleanup(provider.stop)
        clock = patch.object(exposure.time, 'monotonic', return_value=100.)
        clock.start(); self.addCleanup(clock.stop)
        sleeping = patch.object(exposure.time, 'sleep')
        sleeping.start(); self.addCleanup(sleeping.stop)
        launcher = patch.object(exposure.subprocess, 'Popen', side_effect=self.start_forwarder)
        launcher.start(); self.addCleanup(launcher.stop)

    def start_forwarder(self, command, **options):
        self.assertEqual(command, ['gh', 'codespace', 'ports', 'forward', '8089:18092', '-c', 'fixture-personal-space'])
        self.assertEqual(options['env']['GH_TOKEN'], 'fixture-management')
        self.assertEqual(options['env']['GH_HOST'], 'github.com')
        self.assertNotIn('GH_DEBUG', options['env'])
        process = Forwarder(201 + len(self.forwarders))
        process.returncode = self.forwarder_exit
        self.forwarders.append(process)
        self.events.append(('gh-forward',))
        self.registered = True
        return process

    def run_child(self, command, **options):
        if command[0] == '/usr/bin/supervisorctl':
            self.assertEqual(command[:3], ['/usr/bin/supervisorctl', '-c', str(self.config)])
            self.assertEqual(options['timeout'], 15)
            self.events.append(tuple(command[3:]))
            if self.parent_shutdown:
                return subprocess.CompletedProcess(command,1,"error: <class 'xmlrpc.client.Fault'>, <Fault 6: 'SHUTDOWN_STATE'>\n",'')
            if command[3] == 'stop':
                try: self.policy_at_stop.append(self.policy()['enabled'])
                except ValueError: self.policy_at_stop.append('invalid')
                if self.stop_succeeds: self.bridge_state = 'STOPPED'
            if command[3] == 'start': self.bridge_state = 'RUNNING'
            if command[3:] == ['status']:
                output = (f'xvfb RUNNING pid {self.dependency_pid}, uptime 0:01:00\n'
                          'xfce RUNNING pid 102, uptime 0:01:00\n'
                          'desktop RUNNING pid 103, uptime 0:01:00\n'
                          f'bridge {self.bridge_state} pid 104, uptime 0:01:00\n')
            else:
                output = 'bridge '+self.bridge_state+' pid 104, fixture\n' if command[3] == 'status' else 'bridge: stopped\n'
            return subprocess.CompletedProcess(command, 0, output, '')
        if command[0] == sys.executable:
            self.assertEqual(command[1:], ['-B', '-m', 'csos_host.readiness_probe', '--url',
                                          'ws://127.0.0.1:8089/', '--state', str(self.root)])
            self.assertEqual(options['timeout'], 45)
            self.events.append(('preflight',))
            if self.after_preflight: self.after_preflight()
            return subprocess.CompletedProcess(command, self.probe_exit)
        if command[0] == '/usr/bin/xdpyinfo':
            self.assertEqual(command, ['/usr/bin/xdpyinfo', '-display', ':77'])
            self.assertEqual(options['timeout'], 3)
            return subprocess.CompletedProcess(command, 0)
        self.assertEqual(command[0], 'gh')
        self.assertEqual(options['timeout'], 20)
        env = options['env']
        self.assertEqual(env['GH_TOKEN'], 'fixture-management')
        self.assertEqual(env['GH_HOST'], 'github.com')
        self.assertEqual(env['GH_PROMPT_DISABLED'], '1')
        self.assertEqual(env['OPERATOR_FIXTURE'], 'preserve')
        self.assertNotIn('GH_DEBUG', env); self.assertNotIn('DEBUG', env)
        if command[1:4] == ['codespace', 'ports', 'visibility']:
            self.assertEqual(command[4:], [command[4], '-c', 'fixture-personal-space'])
            self.assertIn(command[4], ('8089:private', '8089:public'))
            visibility = command[4].split(':')[1]
            self.events.append(('gh-'+visibility,))
            if not self.cloud_fails and not self.ignore_visibility: self.cloud_visibility = visibility
            output = ''
        else:
            self.assertEqual(command[1:], ['codespace', 'ports', '-c', 'fixture-personal-space',
                                           '--json', 'sourcePort,visibility'])
            self.events.append(('gh-ports',))
            output = json.dumps([{'sourcePort': 8089, 'visibility': self.cloud_visibility}] if self.registered else [])
        return subprocess.CompletedProcess(command, int(self.cloud_fails), output, 'fixture failure')

    def test_ready_retains_private_platform_access(self):
        self.prepare_step()
        status = self.keeper.step()
        self.assertEqual(status['phase'], 'ready')
        self.assertEqual(status['frame_checks'], 1)
        self.assertEqual(self.cloud_visibility, 'private')
        self.assertNotIn(('gh-public',), self.events)

    def test_ready_corrects_an_existing_public_port_to_private(self):
        self.prepare_step()
        self.cloud_visibility = 'public'
        status = self.keeper.step()
        self.assertEqual(status['phase'], 'ready')
        self.assertEqual(self.cloud_visibility, 'private')
        self.assertNotIn(('gh-public',), self.events)

    def test_unobserved_private_change_cannot_claim_ready(self):
        self.prepare_step()
        self.cloud_visibility = 'public'
        self.ignore_visibility = True
        status = self.keeper.step()
        self.assertEqual(status['phase'], 'retry')
        self.assertTrue(status['backend_closed'])

    def test_resume_persists_without_starting_or_publishing_anything(self):
        before = self.policy()
        result = self.keeper.set_enabled(True)
        current = self.policy()
        self.assertEqual({**current, 'enabled': before['enabled'], 'revision': before['revision']}, before)
        self.assertTrue(current['enabled'])
        self.assertNotEqual(current['revision'], before['revision'])
        self.assertEqual(result['control'], current)
        self.assertIsNone(result['backend_closed'])
        self.assertEqual(self.events, [])
        self.assertEqual(os.environ['GH_TOKEN'], 'fixture-inherited')

    def test_pause_saves_first_and_closes_locally_before_cloud_even_when_cloud_fails(self):
        self.keeper.set_enabled(True)
        self.cloud_fails = True
        result = self.keeper.set_enabled(False)
        self.assertFalse(self.policy()['enabled'])
        self.assertTrue(result['backend_closed'])
        self.assertFalse(result['private_confirmed'])
        self.assertEqual(self.events, [('stop','bridge'), ('status','bridge'), ('gh-private',)])
        self.assertEqual(self.policy_at_stop, [False])
        replacement = exposure.Keeper(self.root, self.config)
        self.assertEqual(replacement.read_control()['revision'], result['control']['revision'])
        self.assertFalse(replacement.read_control()['enabled'])

    def test_broken_management_role_does_not_prevent_persistent_local_pause(self):
        self.keeper.set_enabled(True)
        (self.root / 'github.json').write_text('invalid credential record')
        result = self.keeper.set_enabled(False)
        self.assertTrue(result['backend_closed'])
        self.assertFalse(result['private_confirmed'])
        self.assertFalse(self.policy()['enabled'])
        self.assertEqual(self.events, [('stop','bridge'), ('status','bridge')])

    def test_failed_or_uncertain_backend_stop_never_claims_local_closure(self):
        self.bridge_state = 'RUNNING'
        result = self.keeper.set_enabled(False)
        self.assertFalse(result['backend_closed'])
        self.assertTrue(result['private_confirmed'])
        self.assertFalse(self.policy()['enabled'])
        self.bridge_state = 'STOPPED'; self.events.clear()
        with patch.object(exposure.socket, 'create_connection', side_effect=TimeoutError()):
            result = self.keeper.set_enabled(False)
        self.assertFalse(result['backend_closed'])

    def test_invalid_or_failed_resume_write_preserves_policy_and_makes_no_cloud_call(self):
        original = (self.root / 'exposure.json').read_bytes()
        with self.assertRaises(ValueError):
            self.keeper.set_enabled(1)
        with self.assertRaises(ValueError):
            self.keeper.set_enabled(True, token_expires='2099-12-02', token_no_expiry=True)
        for value in (0, False, [], {}):
            with self.subTest(field='expiry',value=value),self.assertRaises(ValueError):
                self.keeper.set_enabled(True, token_expires=value)
            with self.subTest(field='target',value=value),self.assertRaises(ValueError):
                self.keeper.set_enabled(True, codespace=value)
        with patch.object(exposure.os, 'replace', side_effect=OSError('fixture write refusal')):
            with self.assertRaises(OSError):
                self.keeper.set_enabled(True)
        self.assertEqual((self.root / 'exposure.json').read_bytes(), original)
        self.assertEqual(self.events, [])
        self.assertFalse(any(path.name.startswith('.exposure-') for path in self.root.iterdir()))

    def test_update_reads_latest_policy_after_lock_instead_of_overwriting_other_edits(self):
        entered, finished = Event(), Event()
        errors = []
        def resume():
            entered.set()
            try: self.keeper.set_enabled(True)
            except BaseException as error: errors.append(type(error).__name__)
            finally: finished.set()
        with exposure._lock(self.root):
            worker = Thread(target=resume); worker.start()
            self.assertTrue(entered.wait(1))
            self.assertFalse(finished.wait(.05))
            latest = self.policy()
            latest.update(token_expires=None, token_has_no_expiry=True, revision='operator-edit')
            (self.root / 'exposure.json').write_text(json.dumps(latest))
        worker.join(3)
        self.assertFalse(worker.is_alive())
        self.assertEqual(errors, [])
        self.assertTrue(self.policy()['enabled'])
        self.assertTrue(self.policy()['token_has_no_expiry'])
        self.assertIsNone(self.policy()['token_expires'])

    def test_step_paused_or_expired_never_starts_or_publishes(self):
        status = self.keeper.step()
        self.assertEqual(status['phase'], 'paused')
        self.assertTrue(status['backend_closed'])
        self.assertNotIn(('preflight',), self.events)
        self.assertNotIn(('gh-public',), self.events)
        self.keeper.set_enabled(True, token_expires='2000-01-01')
        status = self.keeper.step()
        self.assertEqual(status['phase'], 'credential-expired')
        self.assertNotIn(('gh-public',), self.events)

    def test_ready_requires_preflight_and_cache_rechecks_after_sixty_seconds(self):
        self.prepare_step()
        first = self.keeper.step()
        self.assertEqual(first['phase'], 'ready')
        self.assertEqual(first['frame_checks'], 1)
        self.assertNotIn(('gh-public',), self.events)
        saved = json.loads((self.run_state / 'exposure-status.json').read_text())
        self.assertEqual(saved, first)
        self.assertNotIn('fixture-management', json.dumps(saved))
        self.assertEqual(self.keeper.step()['frame_checks'], 1)
        with patch.object(exposure.time, 'monotonic', return_value=160.):
            self.assertEqual(self.keeper.step()['frame_checks'], 2)

    def test_failed_preflight_keeps_persistent_intent_but_closes_and_never_publishes(self):
        self.prepare_step(); self.probe_exit = 1
        status = self.keeper.step()
        self.assertEqual(status['phase'], 'retry')
        self.assertTrue(status['backend_closed'])
        self.assertTrue(self.policy()['enabled'])
        self.assertNotIn(('gh-public',), self.events)
        self.probe_exit = 0
        self.assertEqual(self.keeper.step()['phase'], 'ready')

    def test_pause_or_replaced_dependency_during_preflight_cannot_publish(self):
        self.prepare_step()
        self.after_preflight = lambda: self.keeper.set_enabled(False)
        self.assertNotEqual(self.keeper.step()['phase'], 'ready')
        self.assertFalse(self.policy()['enabled'])
        self.assertNotIn(('gh-public',), self.events)
        self.after_preflight = None
        self.keeper.set_enabled(True)
        self.bridge_state = 'RUNNING'
        self.after_preflight = lambda: setattr(self, 'dependency_pid', 201)
        self.assertEqual(self.keeper.step()['phase'], 'retry')
        self.assertNotIn(('gh-public',), self.events)

    def test_invalid_policy_fails_locally_closed_without_replacing_operator_bytes(self):
        self.prepare_step()
        (self.root / 'exposure.json').write_text('invalid operator policy')
        status = self.keeper.step()
        self.assertEqual(status['phase'], 'retry')
        self.assertTrue(status['backend_closed'])
        self.assertEqual((self.root / 'exposure.json').read_text(), 'invalid operator policy')
        self.assertNotIn(('gh-public',), self.events)

    def test_missing_port_owns_one_forwarder_and_recovers_after_observed_child_exit(self):
        self.prepare_step(); self.registered = False
        first = self.keeper.step()
        self.assertEqual(first['phase'], 'ready')
        self.assertEqual(first['registration'], 'cloud-cli')
        self.assertEqual(first['forwarder_pid'], 201)
        self.assertEqual(self.keeper.step()['phase'], 'ready')
        self.assertEqual(len(self.forwarders), 1)
        self.forwarders[0].returncode = 0
        self.assertEqual(self.keeper.step()['forwarder_pid'], 202)
        self.assertEqual(len(self.forwarders), 2)
        self.assertTrue(self.keeper.close())
        self.assertEqual(self.forwarders[-1].terminations, 1)

    def test_forwarder_cleanup_retains_the_handle_after_timeout_until_verified_retry(self):
        self.prepare_step(); self.registered = False
        self.assertEqual(self.keeper.step()['phase'], 'ready')
        child = self.forwarders[0]; child.stall = True
        self.assertFalse(self.keeper.close())
        self.assertEqual((child.terminations, child.kills), (1, 1))
        child.stall = False
        self.assertTrue(self.keeper.close())
        self.assertEqual(child.terminations, 2)

    def test_child_that_exits_during_registration_cannot_be_reported_ready(self):
        self.prepare_step(); self.registered = False; self.forwarder_exit = 1
        status = self.keeper.step()
        self.assertEqual(len(self.forwarders), 1)
        self.assertEqual(status['phase'], 'retry')
        self.assertTrue(status['backend_closed'])
        self.assertNotIn(('gh-public',), self.events)
        self.assertTrue(self.keeper.close())

    def test_pause_waits_for_inflight_private_correction_then_remains_closed(self):
        self.prepare_step()
        self.cloud_visibility = 'public'
        entered, release, paused = Event(), Event(), Event()
        errors = []
        def commands(command, **options):
            if command[:5] == ['gh','codespace','ports','visibility','8089:private']:
                entered.set()
                if not release.wait(2): raise TimeoutError('fixture publication barrier')
            return self.run_child(command, **options)
        def publish():
            try: self.keeper.step()
            except BaseException as error: errors.append(type(error).__name__)
        def pause():
            try: self.keeper.set_enabled(False)
            except BaseException as error: errors.append(type(error).__name__)
            finally: paused.set()
        with patch.object(exposure.subprocess, 'run', side_effect=commands):
            publisher, pauser = Thread(target=publish), Thread(target=pause)
            publisher.start()
            try:
                self.assertTrue(entered.wait(1))
                pauser.start()
                self.assertFalse(paused.wait(.05), 'Pause overtook the in-flight cloud transaction')
            finally:
                release.set(); publisher.join(3)
                if pauser.ident is not None: pauser.join(3)
        self.assertFalse(publisher.is_alive() or pauser.is_alive())
        self.assertEqual(errors, [])
        self.assertFalse(self.policy()['enabled'])
        self.assertEqual(self.cloud_visibility, 'private')
        self.assertLess(self.events.index(('gh-private',)), self.events.index(('stop','bridge')))
        self.assertEqual(self.keeper.step()['phase'], 'paused')
        self.assertNotIn(('gh-public',), self.events)

    def test_stopping_during_preflight_cannot_publish_or_clear_persistent_intent(self):
        self.prepare_step()
        stopping = [False]
        self.after_preflight = lambda: stopping.__setitem__(0, True)
        status = self.keeper.step(cancelled=lambda: stopping[0])
        self.assertEqual(status['phase'], 'retry')
        self.assertTrue(status['backend_closed'])
        self.assertTrue(self.policy()['enabled'])
        self.assertNotIn(('gh-public',), self.events)

    def test_cli_status_and_resume_preserve_separate_roles_and_never_claim_ready(self):
        (self.root / 'github.json').write_text('invalid credential role')
        output = io.StringIO()
        with redirect_stdout(output), redirect_stderr(output):
            self.assertEqual(exposure.main(['status','--state',str(self.root)]), 0)
        self.assertFalse(json.loads(output.getvalue())['enabled'])
        output = io.StringIO()
        with redirect_stdout(output), redirect_stderr(output):
            result = exposure.main(['resume','--state',str(self.root),'--supervisor-config',str(self.config)])
        self.assertEqual(result, 0)
        self.assertTrue(json.loads(output.getvalue())['enabled'])
        self.assertNotIn('ready', output.getvalue().lower())
        self.assertTrue(self.policy()['enabled'])
        self.assertEqual(self.events, [])

    def test_cli_pause_requires_matching_keeper_acknowledgement(self):
        def commands(command, **options):
            result = self.run_child(command, **options)
            if command[:5] == ['gh','codespace','ports','visibility','8089:private']:
                control = json.loads((self.root / 'exposure.json').read_text())
                acknowledgement = {'phase':'paused','generation':'fixture-keeper','pid':999,
                    'registration':'declarative-existing','observed_at_utc':'2026-12-02T12:00:00+00:00',
                    'control_revision':control['revision'],'token_expires':control['token_expires'],
                    'backend_closed':True,'private_confirmed':True,'days_left':100}
                (self.run_state / 'exposure-status.json').write_text(json.dumps(acknowledgement))
            return result
        output = io.StringIO()
        with patch.object(exposure.subprocess, 'run', side_effect=commands), redirect_stdout(output), redirect_stderr(output):
            code = exposure.main(['pause','--state',str(self.root),'--supervisor-config',str(self.config)])
        self.assertEqual(code, 0)
        self.assertTrue(json.loads(output.getvalue())['paused'])
        self.assertFalse(self.policy()['enabled'])

    def test_cli_missing_acknowledgement_fails_without_losing_saved_pause(self):
        ticks = iter([100., 136.])
        output = io.StringIO()
        with patch.object(exposure.time, 'monotonic', side_effect=lambda: next(ticks, 136.)), redirect_stdout(output), redirect_stderr(output):
            code = exposure.main(['pause','--state',str(self.root),'--supervisor-config',str(self.config)])
        self.assertEqual(code, 1)
        self.assertIn('acknowledgement', output.getvalue().lower())
        self.assertFalse(self.policy()['enabled'])

    def test_native_parent_shutdown_does_not_turn_keeper_exit_into_false_local_stop_failure(self):
        self.keeper.set_enabled(True)
        self.parent_shutdown=True
        (self.run_state/'supervisord.pid').write_text('12345\n')
        handlers={}
        def register(number,handler):
            if callable(handler):handlers[number]=handler
            return None
        def stopping(delay):
            handlers[exposure.signal.SIGTERM](exposure.signal.SIGTERM,None)
        output=io.StringIO()
        with patch.object(exposure.signal,'signal',side_effect=register), \
             patch.object(exposure.os,'getppid',return_value=12345), \
             patch.dict(os.environ,{'SUPERVISOR_ENABLED':'1'}), \
             patch.object(exposure.time,'sleep',side_effect=stopping),redirect_stderr(output):
            self.assertEqual(exposure._run(self.keeper),0)
        self.assertTrue(self.policy()['enabled'])
        self.assertNotIn(('gh-public',),self.events)

    def test_nonregular_parent_pid_record_is_refused_before_any_stream_read(self):
        with patch.dict(os.environ,{'SUPERVISOR_ENABLED':'1'}), \
             patch.object(Path,'lstat',return_value=SimpleNamespace(st_mode=stat.S_IFIFO)), \
             patch.object(Path,'read_text',side_effect=AssertionError('A FIFO must not be read')):
            self.assertFalse(self.keeper.parent_is_stopping())

    def test_unrelated_or_unproved_parent_cannot_turn_uncertain_stop_into_success(self):
        self.parent_shutdown=True
        (self.run_state/'supervisord.pid').write_text('12345\n')
        handlers={}
        def register(number,handler):
            if callable(handler):handlers[number]=handler
            return None
        def stopping(delay):
            handlers[exposure.signal.SIGTERM](exposure.signal.SIGTERM,None)
        with patch.object(exposure.signal,'signal',side_effect=register), \
             patch.object(exposure.os,'getppid',return_value=23456), \
             patch.dict(os.environ,{'SUPERVISOR_ENABLED':'1'}), \
             patch.object(exposure.time,'sleep',side_effect=stopping):
            self.assertEqual(exposure._run(self.keeper),1)


if __name__ == '__main__':
    unittest.main()
