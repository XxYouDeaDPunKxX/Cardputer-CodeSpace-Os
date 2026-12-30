"""Source persistent exposure interlock; native Supervisor and scoped gh calls.

Policy updates do not establish readiness. A resume persists intent only;
publication still requires the separate keeper's actual dependency/frame checks.
"""
from contextlib import contextmanager
import argparse
from datetime import datetime, timezone
import http.client
import json
import os
from pathlib import Path
import signal
import socket
import stat
import subprocess
import sys
import tempfile
import time

from websockets.utils import generate_key
from .provision import DEFAULT_STATE, load_role, validate_role, _private_directory


@contextmanager
def _lock(state):
    import fcntl
    fd = os.open(state / 'exposure.lock', os.O_CREAT | os.O_RDWR | os.O_NOFOLLOW, 0o600)
    try:
        if os.fstat(fd).st_mode & 0o077:
            raise ValueError('The exposure lock must be private')
        fcntl.flock(fd, fcntl.LOCK_EX)
        yield
    finally:
        os.close(fd)


class Keeper:
    def __init__(self, state, supervisor_config):
        self.state, self.supervisor_config = Path(state), Path(supervisor_config)
        if not self.state.is_absolute() or not self.supervisor_config.is_absolute():
            raise ValueError('Absolute state and Supervisor configuration paths are required')
        self._generation = str(time.time_ns())
        self._ready = False
        self._previous_dependencies = self._previous_bridge = None
        self._last_frame = 0.
        self._frame_checks = 0
        self._registration = 'declarative-existing'
        self._forwarder = None
        self._forwarder_name = None

    def read_control(self):
        return load_role(self.state, 'exposure.json')

    def _supervisor(self, *args):
        return subprocess.run(['/usr/bin/supervisorctl', '-c', str(self.supervisor_config), *args],
                              capture_output=True, text=True, timeout=15)

    def _management_environment(self):
        # Source maintenance can replace this role without rebuilding. Only the
        # child receives its token; no stored/enterprise/debug choice is inherited.
        token = load_role(self.state, 'github.json')
        environment = dict(os.environ, GH_TOKEN=token, GH_HOST='github.com', GH_PROMPT_DISABLED='1')
        environment.pop('GH_DEBUG', None); environment.pop('DEBUG', None)
        return environment

    def _gh(self, *args):
        result = subprocess.run(['gh', *args], env=self._management_environment(),
                                capture_output=True, text=True, timeout=20)
        if result.returncode:
            raise RuntimeError('The management command failed')
        return result.stdout

    def _stop_backend(self):
        try:
            self._supervisor('stop', 'bridge')
            status = self._supervisor('status', 'bridge').stdout.split()
            if status[:2] != ['bridge', 'STOPPED']:
                return False
            try:
                with socket.create_connection(('127.0.0.1', 8089), timeout=1):
                    return False
            except ConnectionRefusedError:
                return True
        except (OSError, subprocess.SubprocessError):
            pass
        return False

    def _close_exposure(self, control):
        closed = self._stop_backend()
        private = False
        try:
            name = (control or {}).get('codespace_name') or os.environ.get('CODESPACE_NAME')
            if not name:
                raise ValueError('Codespace identity is missing')
            self._gh('codespace', 'ports', 'visibility', '8089:private', '-c', name)
            private = True
        except (OSError, ValueError, RuntimeError, subprocess.SubprocessError):
            pass
        return closed, private

    def parent_is_stopping(self):
        """Acknowledge parent-owned shutdown without claiming backend closure."""
        if os.environ.get('SUPERVISOR_ENABLED') != '1':
            return False
        try:
            pidfile=self.supervisor_config.parent/'supervisord.pid'
            if not stat.S_ISREG(pidfile.lstat().st_mode) or int(pidfile.read_text().strip()) != os.getppid():
                return False
            result=self._supervisor('pid')
            return result.returncode != 0 and 'SHUTDOWN_STATE' in result.stdout
        except (OSError,ValueError,subprocess.SubprocessError):
            return False

    def _write(self, path, value):
        _private_directory(path.parent)
        fd, name = tempfile.mkstemp(prefix='.exposure-', dir=path.parent)
        temporary = Path(name)
        try:
            with os.fdopen(fd, 'w', encoding='utf-8', newline='\n') as stream:
                json.dump(value, stream, separators=(',', ':'))
                stream.write('\n'); stream.flush(); os.fsync(stream.fileno())
            os.replace(temporary, path)
        finally:
            temporary.unlink(missing_ok=True)

    def _save_control(self, value):
        validate_role('exposure.json', value)
        self._write(self.state/'exposure.json', value)
        if self.read_control() != value:
            raise OSError('Exposure policy write verification failed')

    def set_enabled(self, enabled, *, token_expires=None, token_no_expiry=False, codespace=None):
        if (type(enabled) is not bool or type(token_no_expiry) is not bool or
                (token_expires is not None and not isinstance(token_expires, str)) or
                (codespace is not None and not isinstance(codespace, str)) or
                (token_expires and token_no_expiry)):
            raise ValueError('Invalid exposure action, target or expiry selection')
        self.read_control()  # Validate the private role/root before opening its lock.
        with _lock(self.state):
            control = dict(self.read_control())  # Do not overwrite another editor's intervening change.
            control.update(enabled=enabled, revision=str(time.time_ns()))
            if token_expires:
                control.update(token_expires=token_expires, token_has_no_expiry=False)
            if token_no_expiry:
                control.update(token_expires=None, token_has_no_expiry=True)
            if codespace:
                control['codespace_name'] = codespace
            self._save_control(control)
            closed, private = self._close_exposure(control) if not enabled else (None, None)
        return {'control': control, 'backend_closed': closed, 'private_confirmed': private}

    @staticmethod
    def _days_remaining(control):
        if control['token_has_no_expiry']:
            return None
        expiry = datetime.fromisoformat(control['token_expires']).date()
        return (expiry - datetime.now(timezone.utc).date()).days

    def _allowed(self, control):
        remaining = self._days_remaining(control)
        return control['enabled'] and (remaining is None or remaining > 0)

    def _states(self, *names):
        result = self._supervisor('status', *names)
        states = {}
        for line in result.stdout.splitlines():
            parts = line.split()
            if len(parts) < 2:
                continue
            pid = int(parts[3].rstrip(',')) if len(parts) >= 4 and parts[2] == 'pid' else None
            states[parts[0]] = parts[1], pid
        return states

    def _dependencies(self):
        states = self._states()
        names = ('xvfb', 'xfce', 'desktop')
        if any(states.get(name, ('', None))[0] != 'RUNNING' or not states[name][1] for name in names):
            raise RuntimeError('A desktop dependency is not running')
        desktop = load_role(self.state, 'desktop.json')
        subprocess.run(['/usr/bin/xdpyinfo', '-display', desktop.display], stdout=subprocess.DEVNULL,
                       stderr=subprocess.DEVNULL, timeout=3, check=True)
        deadline = time.monotonic() + 2
        with socket.create_connection(('127.0.0.1', 5901), timeout=2) as stream:
            hello = bytearray()
            while len(hello) < 5:
                remaining = deadline - time.monotonic()
                if remaining <= 0:
                    raise TimeoutError('Desktop greeting deadline expired')
                stream.settimeout(remaining)
                part = stream.recv(5 - len(hello))
                if not part:
                    raise RuntimeError('Desktop greeting closed')
                hello.extend(part)
            if hello != b'CSOS\1':
                raise RuntimeError('Desktop greeting is invalid')
        return tuple(states[name][1] for name in names)

    def _bridge_identity(self):
        state, pid = self._states('bridge').get('bridge', ('', None))
        if state != 'RUNNING' or not pid:
            raise RuntimeError('The bridge is not running')
        return pid

    def _auth_healthy(self):
        connection = http.client.HTTPConnection('127.0.0.1', 8089, timeout=3)
        try:
            connection.request('GET', '/', headers={'Upgrade': 'websocket', 'Connection': 'Upgrade',
                'Sec-WebSocket-Key': generate_key(), 'Sec-WebSocket-Version': '13'})
            response = connection.getresponse()
            return response.status == 401 and response.getheader('Content-Length') == '0'
        except (OSError, http.client.HTTPException):
            return False
        finally:
            connection.close()

    def _log(self, name, *, append=False):
        directory = self.state / 'logs'
        if directory.is_symlink():
            raise ValueError('The exposure log directory cannot be a symlink')
        directory.mkdir(mode=0o700, exist_ok=True)
        fd = os.open(directory / name, os.O_WRONLY | os.O_CREAT | (os.O_APPEND if append else os.O_TRUNC) |
                     getattr(os, 'O_NOFOLLOW', 0), 0o600)
        return os.fdopen(fd, 'a' if append else 'w', encoding='utf-8')

    def _preflight(self):
        with self._log('preflight.log') as output:
            run = subprocess.run([sys.executable, '-B', '-m', 'csos_host.readiness_probe',
                                  '--url', 'ws://127.0.0.1:8089/', '--state', str(self.state)],
                                 stdout=output, stderr=subprocess.STDOUT, timeout=45)
        if run.returncode:
            raise RuntimeError('The local authentication/frame preflight failed')
        self._last_frame = time.monotonic()
        self._frame_checks += 1

    def _status(self, phase, control, **extra):
        control = control or {}
        value = {'phase': phase, 'generation': self._generation, 'registration': self._registration,
                 'observed_at_utc': datetime.now(timezone.utc).isoformat(), 'pid': os.getpid(),
                 'control_revision': control.get('revision'), 'token_expires': control.get('token_expires'), **extra}
        self._write(self.supervisor_config.parent/'exposure-status.json', value)
        return value

    def _port(self, name):
        ports = json.loads(self._gh('codespace', 'ports', '-c', name, '--json', 'sourcePort,visibility'))
        if not isinstance(ports, list):
            raise ValueError('Invalid cloud port registration response')
        return next((item for item in ports if item.get('sourcePort') == 8089), None)

    def _start_forwarder(self, name):
        if self._forwarder is not None:
            raise RuntimeError('A cloud forwarder is still owned')
        with self._log('cloud-forwarder.log', append=True) as output:
            self._forwarder = subprocess.Popen(['gh', 'codespace', 'ports', 'forward', '8089:18092', '-c', name],
                                               env=self._management_environment(), stdout=output, stderr=subprocess.STDOUT)
        self._forwarder_name = name
        self._registration = 'cloud-cli'

    def close(self):
        """Retain an uncertain child handle so shutdown can retry its cleanup."""
        if self._forwarder is None:
            return True
        try:
            if self._forwarder.poll() is None:
                self._forwarder.terminate()
            try:
                self._forwarder.wait(timeout=5)
            except subprocess.TimeoutExpired:
                self._forwarder.kill()
                self._forwarder.wait(timeout=5)
        except (OSError, subprocess.SubprocessError):
            return False
        self._forwarder = self._forwarder_name = None
        return True

    def step(self, *, cancelled=lambda: False):
        control = None
        try:
            control = self.read_control()
            if cancelled():
                raise InterruptedError('Exposure keeper is stopping')
            days = self._days_remaining(control)
            if not self._allowed(control):
                self._ready = False
                closed, private = self._close_exposure(control)
                if not closed:
                    raise RuntimeError('Backend closure is incomplete')
                phase = 'paused' if not control['enabled'] else 'credential-expired'
                return self._status(phase, control, backend_closed=closed, private_confirmed=private, days_left=days)
            dependencies = self._dependencies()
            if not self._auth_healthy():
                with _lock(self.state):
                    current = self.read_control()
                    if cancelled() or not self._allowed(current) or current['revision'] != control['revision']:
                        raise RuntimeError('Exposure policy changed')
                    started = self._supervisor('start', 'bridge')
                    if started.returncode and 'already started' not in started.stdout.lower():
                        raise RuntimeError('The bridge could not start')
                self._ready = False
                time.sleep(1)
                if not self._auth_healthy():
                    raise RuntimeError('Bridge authentication is not ready')
            bridge = self._bridge_identity()
            if dependencies != self._previous_dependencies or bridge != self._previous_bridge:
                self._ready = False
            if not self._ready or time.monotonic() - self._last_frame >= 60:
                self._preflight()
            name = control['codespace_name'] or os.environ.get('CODESPACE_NAME')
            if not name:
                raise ValueError('Codespace identity is missing')
            if self._forwarder is not None and (self._forwarder.poll() is not None or self._forwarder_name != name):
                if not self.close():
                    raise RuntimeError('Cloud forwarder cleanup is incomplete')
            port = self._port(name)
            if port is None or (self._registration == 'cloud-cli' and self._forwarder is None):
                if self._forwarder is None:
                    self._start_forwarder(name)
                time.sleep(2)
                if self._forwarder.poll() is not None:
                    self.close()
                    raise RuntimeError('The cloud forwarder stopped during registration')
                port = self._port(name)
            if port is None:
                raise RuntimeError('The product port is not registered')
            with _lock(self.state):
                current = self.read_control()
                if cancelled() or not self._allowed(current) or current['revision'] != control['revision']:
                    raise RuntimeError('Exposure policy changed')
                if self._dependencies() != dependencies or self._bridge_identity() != bridge:
                    raise RuntimeError('A desktop dependency changed after preflight')
                if port['visibility'] != 'private':
                    self._gh('codespace', 'ports', 'visibility', '8089:private', '-c', name)
                    observed = self._port(name)
                    if observed is None or observed['visibility'] != 'private':
                        raise RuntimeError('Private port visibility was not observed')
                if cancelled():
                    raise InterruptedError('Exposure keeper is stopping')
                self._ready = True
                self._previous_dependencies, self._previous_bridge = dependencies, bridge
                return self._status('ready', control, days_left=days, renewal_required=days is not None and days <= 7,
                                    bridge_pid=bridge, frame_checks=self._frame_checks,
                                    frame_check_age_seconds=round(time.monotonic() - self._last_frame, 1),
                                    forwarder_pid=self._forwarder.pid if self._forwarder is not None else None)
        except Exception as error:
            self._ready = False
            closed, private = self._close_exposure(control)
            return self._status('retry', control, error_type=type(error).__name__,
                                backend_closed=closed, private_confirmed=private)


def _run(keeper):
    stopped = [False]
    def stop(signum, frame):
        stopped[0] = True  # Do not acquire locks from a Python signal handler.
    previous = {sig: signal.signal(sig, stop) for sig in (signal.SIGINT, signal.SIGTERM)}
    failed = False
    try:
        while not stopped[0]:
            status = keeper.step(cancelled=lambda: stopped[0])
            delay = 5 if status['phase'] in ('paused', 'credential-expired') else 10
            deadline = time.monotonic() + delay
            while not stopped[0] and time.monotonic() < deadline:
                time.sleep(min(.25, max(0., deadline - time.monotonic())))
    except Exception:
        print('Exposure control could not continue.', file=sys.stderr)
        failed = True
    finally:
        try:
            control = keeper.read_control()
        except (OSError, ValueError):
            control = None
        closed, _ = keeper._close_exposure(control)
        failed = failed or (not closed and not keeper.parent_is_stopping())
        if not keeper.close():
            print('Cloud forwarder cleanup is incomplete; resources remain owned while retrying.', file=sys.stderr)
            while not keeper.close():
                time.sleep(1)
        for sig, handler in previous.items():
            signal.signal(sig, handler)
    return 1 if failed else 0


def main(argv=None):
    parser = argparse.ArgumentParser(description='Control persistent CS OS service exposure')
    parser.add_argument('action', choices=('run', 'pause', 'resume', 'status'))
    parser.add_argument('--state', type=Path, default=DEFAULT_STATE)
    parser.add_argument('--supervisor-config', type=Path)
    expiry = parser.add_mutually_exclusive_group()
    expiry.add_argument('--token-expires')
    expiry.add_argument('--token-no-expiry', action='store_true')
    parser.add_argument('--codespace')
    args = parser.parse_args(argv)
    if args.action != 'status' and args.supervisor_config is None:
        parser.error('--supervisor-config is required for this action')
    if args.action == 'run' and (args.token_expires or args.token_no_expiry or args.codespace):
        parser.error('Use pause or resume to change the stored policy')
    try:
        if args.action == 'status':
            print(json.dumps(load_role(args.state, 'exposure.json')))
            return 0
        keeper = Keeper(args.state, args.supervisor_config)
        if args.action == 'run':
            return _run(keeper)
        result = keeper.set_enabled(args.action == 'resume', token_expires=args.token_expires,
                                    token_no_expiry=args.token_no_expiry, codespace=args.codespace)
        control = result['control']
        if args.action == 'resume':
            print(json.dumps({'enabled': True, 'token_expires': control['token_expires']}))
            return 0
        deadline = time.monotonic() + 35
        while time.monotonic() < deadline:
            with _lock(keeper.state):
                current = keeper.read_control()
                if current['revision'] != control['revision'] or current['enabled']:
                    raise RuntimeError('Exposure policy changed while waiting for pause acknowledgement')
                try:
                    with (keeper.supervisor_config.parent / 'exposure-status.json').open(encoding='utf-8') as stream:
                        status = json.loads(stream.read(4097))
                    if (status['phase'] == 'paused' and status['control_revision'] == control['revision']
                            and status['backend_closed'] is True):
                        private = status.get('private_confirmed') is True
                        print(json.dumps({'paused': True, 'private_confirmed': private, 'persists_after_restart': True}))
                        return 0 if private else 1
                except (OSError, ValueError, KeyError, TypeError):
                    pass
            time.sleep(.25)
        print('Pause saved; keeper acknowledgement missing.', file=sys.stderr)
        return 1
    except Exception:
        print('Exposure control failed.', file=sys.stderr)
        return 1


if __name__ == '__main__':
    raise SystemExit(main())
