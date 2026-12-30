"""Keep the private session bus alive through XFCE's native logout cleanup."""
import argparse
import json
import os
from pathlib import Path
import shutil
import signal
import subprocess
import sys
import tempfile
import time
import xml.etree.ElementTree as ET

from .desktop_session import prepare_environment, _private_directory


def run(state, assets, base, *, run_state):
    state, assets, run_state = Path(state), Path(assets), Path(run_state)
    if not run_state.is_absolute():
        raise ValueError('The desktop runtime directory must be absolute')
    _private_directory(run_state)
    guard = run_state / 'desktop-scope.json'
    # An unproved previous lifetime must not acquire another set of agents.
    fd = os.open(guard, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
    with os.fdopen(fd, 'w', encoding='utf-8') as stream:
        environment = prepare_environment(state, base)
        for key in ('DBUS_SESSION_BUS_ADDRESS', 'DBUS_SESSION_BUS_PID',
                    'DBUS_SESSION_BUS_WINDOWID', 'DBUS_STARTER_ADDRESS',
                    'DBUS_STARTER_BUS_TYPE', 'SESSION_MANAGER'):
            environment.pop(key, None)
        directory = Path(tempfile.mkdtemp(prefix='.desktop-scope-', dir=run_state))
        json.dump({'version': 1, 'owner': os.getpid(), 'directory': str(directory)}, stream)
        stream.flush()
        os.fsync(stream.fileno())
    address = 'unix:path=' + str(directory / 'bus')
    config = directory / 'session.conf'
    root = ET.Element('busconfig')
    ET.SubElement(root, 'include').text = '/usr/share/dbus-1/session.conf'
    ET.SubElement(root, 'listen').text = address
    with os.fdopen(os.open(config, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600), 'wb') as stream:
        ET.ElementTree(root).write(stream, encoding='utf-8', xml_declaration=True)
    stopping = False
    def stop(signum, frame):
        nonlocal stopping
        stopping = True
    previous = {sig: signal.signal(sig, stop) for sig in (signal.SIGTERM, signal.SIGINT)}
    try:
        child = subprocess.Popen(['/usr/bin/dbus-run-session', '--config-file', str(config), '--',
            sys.executable, '-B', '-m', 'csos_host.desktop_session',
            '--state', str(state), '--assets', str(assets)], env=environment)
        requested = False
        while child.poll() is None:
            if stopping and not requested:
                try:
                    subprocess.run(['dbus-send', '--session', '--print-reply', '--reply-timeout=2000',
                        '--dest=org.xfce.SessionManager', '/org/xfce/SessionManager',
                        'org.xfce.Session.Manager.Logout', 'boolean:false', 'boolean:true'],
                        env={**environment, 'DBUS_SESSION_BUS_ADDRESS': address},
                        check=True, capture_output=True, timeout=3)
                    requested = True
                except (OSError, subprocess.SubprocessError):
                    pass  # The native bus/session may still be starting. Retain ownership.
            time.sleep(0.2)
        result = child.wait()
        if result == 0:
            if directory.resolve().parent != run_state.resolve() or not directory.name.startswith('.desktop-scope-'):
                raise ValueError('Invalid desktop scope cleanup path')
            shutil.rmtree(directory)
            guard.unlink()
        return result if result >= 0 else 1
    finally:
        for sig, handler in previous.items():
            signal.signal(sig, handler)


def main(argv=None):
    parser = argparse.ArgumentParser(description='Own the native Linux desktop session lifetime')
    parser.add_argument('--state', type=Path, required=True)
    parser.add_argument('--assets', type=Path, required=True)
    parser.add_argument('--runtime', type=Path, required=True)
    args = parser.parse_args(argv)
    if sys.platform != 'linux':
        print('The desktop scope requires Linux/XFCE.', file=sys.stderr)
        return 2
    try:
        return run(args.state, args.assets, os.environ.copy(), run_state=args.runtime)
    except (OSError, ValueError, RuntimeError, subprocess.SubprocessError):
        print('The native desktop scope could not complete its lifetime.', file=sys.stderr)
        return 1


if __name__ == '__main__':
    raise SystemExit(main())
