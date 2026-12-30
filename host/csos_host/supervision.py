"""Source native Supervisor tree bound to one explicit new-product release.

This composes real programs; process launch alone does not establish readiness.
"""

import configparser
import argparse
import hashlib
import io
import json
import os
from pathlib import Path
import secrets
import shlex
import stat
import subprocess
import sys
import tempfile

from .desktop_session import prepare_environment, _paths
from .provision import DEFAULT_STATE, load_state, _private_directory
from . import runtime_install as runtime
from . import host_paths

from .server import HostConfig


def configuration(state, release, desktop, *, run_state):
    state, release, run_state = Path(state), Path(release), Path(run_state)
    if (
        not isinstance(desktop, HostConfig)
        or any(
            not path.is_absolute() or any(char in str(path) for char in '\r\n;#')
            for path in (state, release, run_state)
        )
        or any(char in desktop.display for char in '\r\n;#')
    ):
        raise ValueError(
            'Validated desktop configuration and safe absolute native paths are required'
        )
    config = configparser.ConfigParser()

    def section(name, values):
        # Native4.2.5 expands process logfile names twice, unlike commands and
        # global paths. Preserve a literal percent through both native stages.
        config[name] = {
            key: str(value).replace(
                '%', '%%%%' if key in ('stdout_logfile', 'stderr_logfile') else '%%'
            )
            for key, value in values.items()
        }

    section('unix_http_server', {'file': run_state / 'supervisor.sock', 'chmod': '0600'})
    section(
        'supervisord',
        {
            'logfile': state / 'logs/supervisord.log',
            'pidfile': run_state / 'supervisord.pid',
            'childlogdir': state / 'logs',
            'logfile_maxbytes': '1MB',
            'logfile_backups': 1,
        },
    )
    section(
        'rpcinterface:supervisor',
        {'supervisor.rpcinterface_factory': 'supervisor.rpcinterface:make_main_rpcinterface'},
    )
    section('supervisorctl', {'serverurl': 'unix://' + str(run_state / 'supervisor.sock')})
    python = [str(release / 'venv/bin/python'), '-B', '-m']
    commands = {
        'xvfb': [
            '/usr/bin/Xvfb',
            desktop.display,
            '-screen',
            '0',
            '640x480x24',
            '+extension',
            'XTEST',
            '-nolisten',
            'tcp',
            '-nolock',
            '-nolisten',
            'unix',
            '-listen',
            'local',
            '-auth',
            str(run_state / 'Xauthority'),
        ],
        'xfce': [
            *python,
            'csos_host.desktop_scope',
            '--state',
            str(state),
            '--assets',
            str(release / 'desktop'),
            '--runtime',
            str(run_state),
        ],
        'desktop': [
            *python,
            'csos_host',
            '--config',
            str(state / 'desktop.json'),
            '--presence-lease',
            str(run_state / 'presence-lease.json'),
        ],
        'bridge': [*python, 'csos_host.bridge', '--config', str(state / 'bridge.json')],
        'port-keeper': [
            *python,
            'csos_host.exposure',
            'run',
            '--state',
            str(state),
            '--supervisor-config',
            str(run_state / 'supervisord.conf'),
        ],
        'csos-presence': [
            '/usr/bin/env',
            'node',
            str(release / 'host/presence_rpc.cjs'),
            '--lease',
            str(run_state / 'presence-lease.json'),
            '--control',
            str(state / 'exposure.json'),
        ],
    }
    priorities = {
        'xvfb': 10,
        'xfce': 20,
        'desktop': 30,
        'bridge': 40,
        'port-keeper': 50,
        'csos-presence': 999,
    }
    for name, command in commands.items():
        presence = name == 'csos-presence'
        section(
            'program:' + name,
            {
                'command': shlex.join(command),
                'priority': priorities[name],
                'autostart': str(name != 'bridge').lower(),
                'autorestart': 'true',
                'startsecs': 2 if presence else 1,
                'startretries': 3 if presence else 30,
                'stopasgroup': str(name != 'xfce').lower(),
                'killasgroup': 'true',
                'stopsignal': 'TERM',
                'stopwaitsecs': 5 if presence else 10,
                'redirect_stderr': 'true',
                'stdout_logfile': state / ('logs/' + name + '.log'),
                'stdout_logfile_maxbytes': '1MB',
                'stdout_logfile_backups': 1,
            },
        )
    return config


def _write(path, text):
    fd, name = tempfile.mkstemp(prefix='.startup-', dir=path.parent)
    temporary = Path(name)
    try:
        with os.fdopen(fd, 'w', encoding='utf-8', newline='\n') as stream:
            stream.write(text)
            stream.flush()
            os.fsync(stream.fileno())
        os.replace(temporary, path)
    finally:
        temporary.unlink(missing_ok=True)


def _private_text(path):
    info = path.lstat()
    if not stat.S_ISREG(info.st_mode) or (os.name == 'posix' and info.st_mode & 0o077):
        raise ValueError('A private regular startup record is required')
    return path.read_text(encoding='utf-8')


def _output(path):
    fd = os.open(path, os.O_WRONLY | os.O_CREAT | os.O_TRUNC | getattr(os, 'O_NOFOLLOW', 0), 0o600)
    return os.fdopen(fd, 'w', encoding='utf-8')


def _environment(state, release, desktop, base, run_state):
    paths = _paths(state)[1]
    environment = {
        **base,
        **{key: str(value) for key, value in paths.items()},
        'DISPLAY': desktop.display,
        'XAUTHORITY': str(run_state / 'Xauthority'),
        'PYTHONPATH': str(release / 'host'),
        'PYTHONDONTWRITEBYTECODE': '1',
        'PYTHONSAFEPATH': '1',
    }
    for key in (
        'CSOS_BRIDGE_USER',
        'CSOS_BRIDGE_PASSWORD',
        'CSOS_CXL_PIN',
        'CSOS_GH_TOKEN',
        'GH_TOKEN',
        'GITHUB_TOKEN',
        'GH_DEBUG',
        'DEBUG',
        'PYTHONHOME',
        'SESSION_MANAGER',
        'DBUS_SESSION_BUS_ADDRESS',
        'DBUS_SESSION_BUS_PID',
        'DBUS_SESSION_BUS_WINDOWID',
        'DBUS_STARTER_BUS_TYPE',
        'DBUS_STARTER_ADDRESS',
    ):
        environment.pop(key, None)
    return environment


def _observed_instance(pid, state, release, environment):
    directory = Path('/proc') / str(pid)
    started = directory.joinpath('stat').read_text().rsplit(')', 1)[1].split()[19]
    command = directory.joinpath('cmdline').read_bytes().decode('utf-8').rstrip('\0').split('\0')
    if (
        not any(Path(item).name == 'supervisord' for item in command)
        or '-c' not in command
        or command[command.index('-c') + 1] != str(state / 'supervisord.conf')
    ):
        raise RuntimeError('The observed Supervisor command belongs to another instance')
    actual = dict(
        item.split('=', 1)
        for item in directory.joinpath('environ').read_bytes().decode('utf-8').split('\0')
        if '=' in item
    )
    keys = (
        'HOME',
        'XDG_CONFIG_HOME',
        'XDG_DATA_HOME',
        'XDG_STATE_HOME',
        'XDG_CACHE_HOME',
        'DISPLAY',
        'XAUTHORITY',
        'PYTHONPATH',
        'PYTHONDONTWRITEBYTECODE',
        'PYTHONSAFEPATH',
    )
    if any(actual.get(key) != environment[key] for key in keys):
        raise RuntimeError(
            'The observed Supervisor environment differs from the identified desktop'
        )
    return {'pid': pid, 'start': started, 'command': str(state / 'supervisord.conf')}


def _native_pid(state):
    run = subprocess.run(
        ['/usr/bin/supervisorctl', '-c', str(state / 'supervisord.conf'), 'pid'],
        capture_output=True,
        text=True,
        timeout=15,
        check=True,
    )
    pid = int(run.stdout.strip())
    pidfile = state / 'supervisord.pid'
    # Native Supervisor uses its ordinary022 umask here. The validated private
    # parent protects this nonsecret record; our config/instance JSON stay0600.
    if not stat.S_ISREG(pidfile.lstat().st_mode):
        raise ValueError('The Supervisor PID file must be a regular file')
    if pid <= 0 or int(pidfile.read_text(encoding='ascii').strip()) != pid:
        raise RuntimeError('The Supervisor PID file and native controller disagree')
    return pid


def _instance_record(state, release, config_hash, environment):
    pid = _native_pid(state)
    observed = _observed_instance(pid, state, release, environment)
    if observed['pid'] != pid or observed['command'] != str(state / 'supervisord.conf'):
        raise RuntimeError('The native process identity changed during observation')
    return {'version': 1, 'release': release.name, 'configuration': config_hash, **observed}


def start(source, state, base, *, installation, run_state):
    """Start/reuse a proved native owner, without claiming desktop readiness."""
    state, installation, run_state = Path(state), Path(installation), Path(run_state)
    operational = load_state(state)
    _private_directory(run_state)
    release = runtime.check(source, installation)
    config = configuration(state, release, operational.desktop, run_state=run_state)
    rendered = io.StringIO()
    config.write(rendered)
    text = rendered.getvalue()
    digest = hashlib.sha256(text.encode('utf-8')).hexdigest()
    environment = _environment(state, release, operational.desktop, base, run_state)
    with runtime._exclusive(installation):
        # Source/config drift must not race an update after taking ownership.
        if runtime.check(source, installation) != release:
            raise RuntimeError('The active release changed during startup')
        markers = (run_state / 'supervisord.pid', run_state / 'supervisor.sock')
        if any(path.exists() or path.is_symlink() for path in markers):
            recorded = json.loads(_private_text(run_state / 'supervisor-instance.json'))
            if (
                not isinstance(recorded, dict)
                or type(recorded.get('version')) is not int
                or recorded['version'] != 1
            ):
                raise ValueError('A version1 native Supervisor instance record is required')
            if _private_text(run_state / 'supervisord.conf') != text:
                raise RuntimeError('The retained Supervisor configuration differs')
            observed = _instance_record(run_state, release, digest, environment)
            if recorded != observed:
                raise RuntimeError('The retained Supervisor identity differs')
            return {'started': False, 'pid': observed['pid'], 'release': release.name}
        scope = run_state / 'desktop-scope.json'
        if scope.exists() or scope.is_symlink():
            raise RuntimeError('The previous desktop scope has not completed cleanup')
        environment = prepare_environment(state, environment)
        logs = state / 'logs'
        if logs.is_symlink():
            raise ValueError('The native log directory cannot be a symlink')
        logs.mkdir(mode=0o700, exist_ok=True)
        _private_directory(logs)
        with _output(logs / 'audio-setup.log') as output:
            subprocess.run(
                [
                    str(runtime.environment_python(release)),
                    '-B',
                    '-m',
                    'csos_host.virtual_audio',
                    '--config-home',
                    environment['XDG_CONFIG_HOME'],
                ],
                env=environment,
                stdout=output,
                stderr=subprocess.STDOUT,
                check=True,
            )
        fd, name = tempfile.mkstemp(prefix='.Xauthority-', dir=run_state)
        authority = Path(name)
        os.close(fd)
        try:
            subprocess.run(
                [
                    'xauth',
                    '-f',
                    str(authority),
                    'add',
                    operational.desktop.display,
                    '.',
                    secrets.token_hex(16),
                ],
                env=environment,
                stdout=subprocess.DEVNULL,
                stderr=subprocess.DEVNULL,
                check=True,
            )
            os.replace(authority, run_state / 'Xauthority')
        finally:
            authority.unlink(missing_ok=True)
        _write(run_state / 'supervisord.conf', text)
        with _output(logs / 'startup.log') as output:
            subprocess.run(
                ['/usr/bin/supervisord', '-c', str(run_state / 'supervisord.conf')],
                env=environment,
                stdout=output,
                stderr=subprocess.STDOUT,
                check=True,
            )
        observed = _instance_record(run_state, release, digest, environment)
        _write(
            run_state / 'supervisor-instance.json',
            json.dumps(observed, separators=(',', ':')) + '\n',
        )
        return {'started': True, 'pid': observed['pid'], 'release': release.name}


def main(argv=None):
    parser = argparse.ArgumentParser(
        description='Start the identified native CS OS host process tree'
    )
    parser.add_argument('--source', type=Path, required=True)
    parser.add_argument('--state', type=Path, default=DEFAULT_STATE)
    parser.add_argument('--installation', type=Path)
    parser.add_argument('--runtime', type=Path)
    args = parser.parse_args(argv)
    if sys.platform != 'linux':
        print('The host process tree requires Linux.', file=sys.stderr)
        return 2
    try:
        try:
            load_state(args.state)
        except FileNotFoundError:
            print(
                'Host not configured. Supply the four CSOS credentials and explicit management-token expiry.'
            )
            return 0
        paths = host_paths.select(
            args.state, installation=args.installation, run_state=args.runtime
        )
        result = start(
            args.source,
            paths.state,
            os.environ,
            installation=paths.installation,
            run_state=paths.run,
        )
    except Exception:
        print('Host startup could not establish a verified native process owner.', file=sys.stderr)
        return 1
    print(json.dumps(result))
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
