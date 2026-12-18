"""Source virtual PulseAudio devices and first-use defaults, with readback.

This owns provisioning, not PCM/session activation. Shared user daemon/devices
are retained; completed host stream owners release each actual session's PCM.
"""

import argparse
from contextlib import contextmanager
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile

_IDENTITY = {'version': 1, 'audio_defaults': 'cardputer-codespace-os'}


@contextmanager
def _locked(directory):
    if sys.platform != 'linux':
        raise OSError('Virtual audio provisioning requires Linux')
    import fcntl

    fd = os.open(directory / 'audio-setup.lock', os.O_CREAT | os.O_RDWR | os.O_NOFOLLOW, 0o600)
    try:
        fcntl.flock(fd, fcntl.LOCK_EX | fcntl.LOCK_NB)
        yield
    finally:
        os.close(fd)


def _run(*command):
    env = os.environ.copy()
    env['LC_ALL'] = 'C'
    return subprocess.run(list(command), check=True, capture_output=True, text=True, env=env)


def _json(*command):
    return json.loads(_run('pactl', '--format=json', *command).stdout)


def _info():
    info = _json('info')
    if not isinstance(info, dict):
        raise ValueError('Invalid PulseAudio server information')
    server = info.get('server_string')
    if not isinstance(server, str) or not (
        (server.startswith('unix:') and len(server) > 5) or Path(server).is_absolute()
    ):
        raise ValueError('Virtual audio requires a local Unix PulseAudio server')
    return info


def _find(kind, name):
    rows = _json('list', kind)
    if not isinstance(rows, list) or any(not isinstance(row, dict) for row in rows):
        raise ValueError('Invalid PulseAudio device information')
    found = [row for row in rows if row.get('name') == name]
    if len(found) > 1:
        raise ValueError('Ambiguous virtual audio device')
    return found[0] if found else None


def _validate(row, driver):
    if (
        row is None
        or not isinstance(row.get('driver'), str)
        or Path(row['driver']).name != driver
        or not isinstance(row.get('sample_specification'), str)
        or not re.fullmatch(r'\S+ 1ch 16000Hz', row['sample_specification'])
        or row.get('channel_map') != 'mono'
        or type(row.get('owner_module')) is not int
    ):
        raise ValueError('Named virtual audio device does not match the source configuration')


def _marker(path):
    def unique(pairs):
        value = {}
        for key, item in pairs:
            if key in value:
                raise ValueError('Duplicate audio defaults field')
            value[key] = item
        return value

    if path.is_symlink():
        raise ValueError('Audio defaults marker cannot be a symlink')
    try:
        value = json.loads(path.read_text(encoding='utf-8'), object_pairs_hook=unique)
    except FileNotFoundError:
        return False
    if not isinstance(value, dict) or type(value.get('version')) is not int or value != _IDENTITY:
        raise ValueError('Invalid fresh audio defaults state')
    return True


def _commit(path):
    fd, temporary = tempfile.mkstemp(prefix='.audio-defaults-', dir=path.parent)
    try:
        with os.fdopen(fd, 'w', encoding='utf-8', newline='\n') as stream:
            json.dump(_IDENTITY, stream, separators=(',', ':'))
            stream.write('\n')
            stream.flush()
            os.fsync(stream.fileno())
        try:
            os.link(temporary, path)
        except FileExistsError:
            pass
        if not _marker(path):
            raise OSError('Audio defaults write verification failed')
    finally:
        Path(temporary).unlink(missing_ok=True)


def setup(config_home):
    directory = Path(config_home) / 'cardputer-codespace-os'
    if directory.is_symlink():
        raise ValueError('Audio configuration directory cannot be a symlink')
    directory.mkdir(mode=0o700, parents=True, exist_ok=True)
    directory.chmod(0o700)
    with _locked(directory):
        marker = directory / 'audio-defaults.json'
        initialized = _marker(marker)
        if not os.environ.get('PULSE_SERVER'):
            _run(
                'pulseaudio',
                '--start',
                '--exit-idle-time=-1',
                '--log-target=file:' + str(directory / 'pulse.log'),
            )
        _info()  # A successful daemon launch/PID is not device readiness.
        for name, description in (
            ('csos_output', 'CS_OS_Speaker'),
            ('csos_mic_feed', 'CS_OS_Mic_Feed'),
        ):
            sink = _find('sinks', name)
            if sink is None:
                _run(
                    'pactl',
                    'load-module',
                    'module-null-sink',
                    'norewinds=1',
                    'sink_name=' + name,
                    'rate=16000',
                    'channels=1',
                    'sink_properties=device.description=' + description,
                )
                sink = _find('sinks', name)
            _validate(sink, 'module-null-sink.c')
            monitor = _find('sources', name + '.monitor')
            _validate(monitor, 'module-null-sink.c')
            if (
                sink.get('monitor_source') != name + '.monitor'
                or monitor.get('monitor_source') != name
                or monitor['owner_module'] != sink['owner_module']
            ):
                raise ValueError('Virtual monitor does not belong to the named sink')
        microphone = _find('sources', 'csos_microphone')
        if microphone is None:
            _run(
                'pactl',
                'load-module',
                'module-remap-source',
                'master=csos_mic_feed.monitor',
                'source_name=csos_microphone',
                'source_properties=device.description=CS_OS_Microphone',
            )
            microphone = _find('sources', 'csos_microphone')
        _validate(microphone, 'module-remap-source.c')
        if (
            not isinstance(microphone.get('properties'), dict)
            or microphone['properties'].get('device.master_device') != 'csos_mic_feed.monitor'
        ):
            raise ValueError('Virtual microphone master does not match the source feed')
        if not initialized:
            _run('pactl', 'set-default-sink', 'csos_output')
            _run('pactl', 'set-default-source', 'csos_microphone')
            info = _info()
            if (
                info.get('default_sink_name') != 'csos_output'
                or info.get('default_source_name') != 'csos_microphone'
            ):
                raise ValueError('Audio defaults were not observed after configuration')
            _commit(marker)
    return True


def main(argv=None):
    parser = argparse.ArgumentParser(
        description='Provision the existing CS OS virtual audio devices'
    )
    parser.add_argument('--config-home', type=Path, required=True)
    args = parser.parse_args(argv)
    if sys.platform != 'linux':
        print('Virtual audio provisioning requires Linux/PulseAudio.', file=sys.stderr)
        return 2
    try:
        setup(args.config_home)
    except (OSError, ValueError, subprocess.SubprocessError):
        print(
            'Virtual audio setup failed; device/default verification is incomplete.',
            file=sys.stderr,
        )
        return 1
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
