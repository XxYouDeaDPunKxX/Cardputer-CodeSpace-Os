"""Checked source snapshot + standard venv, activated only after verification.

Replaces source0592cf7 sync-server's individual copied extensions. Supervisor
still owns services; this module neither starts them nor rewrites user settings.
"""

import argparse
from contextlib import contextmanager
import hashlib
import json
import os
from pathlib import Path, PurePosixPath
import re
import shutil
import subprocess
import sys
import tempfile
import venv

_ROOTS = ('host', 'desktop', '.devcontainer')


def _encoded(value):
    return (json.dumps(value, sort_keys=True, separators=(',', ':')) + '\n').encode('utf-8')


def _json(path):
    def unique(pairs):
        value = {}
        for key, item in pairs:
            if key in value:
                raise ValueError('Duplicate runtime identity field')
            value[key] = item
        return value

    if path.is_symlink():
        raise ValueError('Runtime identity cannot be a symlink')
    return json.loads(path.read_text(encoding='utf-8'), object_pairs_hook=unique)


def _files(source, *, installed=False):
    files = {}
    for name in _ROOTS:
        root = source / name
        if root.is_symlink():
            raise ValueError('Runtime source cannot be a symlink')
        if not root.exists():
            continue
        if not root.is_dir():
            raise ValueError('Invalid runtime source directory')
        for path in sorted(root.rglob('*')):
            if '__pycache__' in path.parts or path.suffix in ('.pyc', '.pyo'):
                if installed:
                    raise ValueError('Installed runtime contains untracked bytecode')
                continue
            if path.is_symlink():
                raise ValueError('Runtime source cannot contain symlinks')
            if path.is_dir():
                continue
            if not path.is_file():
                raise ValueError('Invalid runtime source file')
            files[path.relative_to(source).as_posix()] = path.read_bytes()
    if 'host/csos_host/__init__.py' not in files or 'host/requirements.lock' not in files:
        raise ValueError('The complete host source and dependency lock are required')
    return files


def _manifest(files):
    content = {
        'version': 1,
        'files': {name: hashlib.sha256(data).hexdigest() for name, data in files.items()},
    }
    return {**content, 'release': hashlib.sha256(_encoded(content)).hexdigest()}


def _pins(path):
    pins = {}
    for line in path.read_text(encoding='utf-8').splitlines():
        line = line.strip()
        if not line or line.startswith('#'):
            continue
        if not re.fullmatch(r'[A-Za-z0-9][A-Za-z0-9_.-]*==[A-Za-z0-9][A-Za-z0-9_.+!-]*', line):
            raise ValueError('Exact runtime dependency pins are required')
        name, version = line.split('==')
        name = re.sub(r'[-_.]+', '-', name).lower()
        if name in pins:
            raise ValueError('Duplicate runtime dependency pin')
        pins[name] = version
    if not pins:
        raise ValueError('The runtime dependency lock cannot be empty')
    return pins


def _verify_source(release):
    recorded = _json(release / 'release.json')
    if (
        not isinstance(recorded, dict)
        or set(recorded) != {'version', 'files', 'release'}
        or type(recorded['version']) is not int
        or recorded['version'] != 1
        or recorded != _manifest(_files(release, installed=True))
        or recorded['release'] != release.name
    ):
        raise ValueError('Installed runtime source identity differs')
    return recorded


def environment_python(release):
    return release / 'venv' / ('Scripts/python.exe' if os.name == 'nt' else 'bin/python')


def _verify_environment(release):
    if (release / 'venv').is_symlink():
        raise ValueError('Runtime environment cannot be a symlink')
    pins = _pins(release / 'host/requirements.lock')
    script = (
        'import importlib.metadata as m,json,re;'
        'print(json.dumps([(re.sub(r"[-_.]+","-",d.metadata["Name"]).lower(),d.version) for d in m.distributions()]))'
    )
    result = subprocess.run(
        [str(environment_python(release)), '-I', '-c', script],
        check=True,
        capture_output=True,
        text=True,
    )
    actual = json.loads(result.stdout)
    if len(actual) != len(pins) or dict(actual) != pins:
        raise ValueError('Installed runtime dependencies differ from the lock')
    return pins


def _build_environment(release):
    destination = release / 'venv'
    if destination.is_symlink():
        raise ValueError('Runtime environment cannot be a symlink')
    venv.EnvBuilder(with_pip=False).create(destination)
    pip = [sys.executable, '-m', 'pip', '--python', str(environment_python(release))]
    subprocess.run(
        [
            *pip,
            'install',
            '--disable-pip-version-check',
            '--no-input',
            '--only-binary=:all:',
            '-r',
            str(release / 'host/requirements.lock'),
        ],
        check=True,
        capture_output=True,
    )
    subprocess.run([*pip, 'check'], check=True, capture_output=True)


def _sync_directory(path):
    if os.name == 'posix':
        fd = os.open(path, os.O_RDONLY | os.O_DIRECTORY)
        try:
            os.fsync(fd)
        finally:
            os.close(fd)


def _write(path, value):
    fd, temporary = tempfile.mkstemp(prefix='.runtime-', dir=path.parent)
    try:
        with os.fdopen(fd, 'wb') as stream:
            stream.write(_encoded(value))
            stream.flush()
            os.fsync(stream.fileno())
        os.replace(temporary, path)
        _sync_directory(path.parent)
    finally:
        Path(temporary).unlink(missing_ok=True)


@contextmanager
def _exclusive(state):
    if sys.platform != 'linux':
        raise OSError('Runtime installation requires Linux')
    import fcntl

    fd = os.open(state / 'install.lock', os.O_CREAT | os.O_RDWR | os.O_NOFOLLOW, 0o600)
    try:
        fcntl.flock(fd, fcntl.LOCK_EX | fcntl.LOCK_NB)
        yield
    finally:
        os.close(fd)


def _stopped(state):
    # Normal Supervisor shutdown removes these. A retained PID/socket cannot
    # prove child cleanup: fail closed rather than guessing from PID reuse.
    if any(
        (state / name).exists() or (state / name).is_symlink()
        for name in ('supervisord.pid', 'supervisor.sock', 'desktop-scope.json')
    ):
        raise RuntimeError('Stop Supervisor and verify its cleanup before updating the runtime')


def _state(state):
    state = Path(state)
    if state.is_symlink():
        raise ValueError('Runtime state cannot be a symlink')
    state.mkdir(mode=0o700, parents=True, exist_ok=True)
    if not state.is_dir() or (os.name == 'posix' and state.stat().st_mode & 0o077):
        raise ValueError('Runtime state must be a private directory')
    return state


def _stage(source, state):
    files = _files(source)
    manifest = _manifest(files)
    _pins(source / 'host/requirements.lock')
    releases = state / 'releases'
    if releases.is_symlink():
        raise ValueError('Runtime release directory cannot be a symlink')
    releases.mkdir(mode=0o700, exist_ok=True)
    release = releases / manifest['release']
    if release.exists() or release.is_symlink():
        if release.is_symlink():
            raise ValueError('Runtime release cannot be a symlink')
        _verify_source(release)
        return release
    staging = Path(tempfile.mkdtemp(prefix='.staging-', dir=releases))
    try:
        for name, data in files.items():
            target = staging / PurePosixPath(name)
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(data)
        (staging / 'release.json').write_bytes(_encoded(manifest))
        os.rename(staging, release)
        _sync_directory(releases)
    finally:
        if staging.exists():
            if staging.resolve().parent != releases.resolve():
                raise ValueError('Invalid staging cleanup path')
            shutil.rmtree(staging)
    _verify_source(release)
    return release


def install(source, state, *, service_state=None):
    state = _state(state)
    source = Path(source)
    with _exclusive(state):
        _stopped(Path(service_state) if service_state is not None else state)
        release = _stage(source, state)
        if not (release / 'environment.json').exists():
            _build_environment(release)
            _write(
                release / 'environment.json', {'version': 1, 'pins': _verify_environment(release)}
            )
        verify(release)
        if _manifest(_files(source))['release'] != release.name:
            raise ValueError('Checkout changed during runtime installation')
        _write(state / 'active-release.json', {'version': 1, 'release': release.name})
        return release


def verify(release):
    release = Path(release)
    if release.is_symlink():
        raise ValueError('Runtime release cannot be a symlink')
    _verify_source(release)
    marker = _json(release / 'environment.json')
    if (
        not isinstance(marker, dict)
        or type(marker.get('version')) is not int
        or marker != {'version': 1, 'pins': _verify_environment(release)}
    ):
        raise ValueError('Runtime environment identity differs')
    return release


def check(source, state):
    state = Path(state)
    if (
        state.is_symlink()
        or not state.is_dir()
        or (state / 'releases').is_symlink()
        or (os.name == 'posix' and state.stat().st_mode & 0o077)
    ):
        raise ValueError('Invalid private runtime state')
    pointer = _json(state / 'active-release.json')
    if (
        not isinstance(pointer, dict)
        or set(pointer) != {'version', 'release'}
        or type(pointer['version']) is not int
        or pointer['version'] != 1
        or not isinstance(pointer['release'], str)
        or not re.fullmatch('[a-f0-9]{64}', pointer['release'])
    ):
        raise ValueError('Invalid active runtime identity')
    release = state / 'releases' / pointer['release']
    verify(release)
    if _manifest(_files(Path(source)))['release'] != release.name:
        raise ValueError(
            'Runtime differs from checkout; stop services and explicitly install the new release'
        )
    return release


def main(argv=None):
    parser = argparse.ArgumentParser(
        description='Install or check the identified CS OS Linux runtime'
    )
    parser.add_argument('action', choices=('install', 'check'))
    parser.add_argument('--source', type=Path, required=True)
    parser.add_argument('--state', type=Path, required=True)
    parser.add_argument('--service-state', type=Path)
    args = parser.parse_args(argv)
    if sys.platform != 'linux':
        print('Runtime installation requires Linux.', file=sys.stderr)
        return 2
    try:
        release = (
            install(args.source, args.state, service_state=args.service_state)
            if args.action == 'install'
            else check(args.source, args.state)
        )
    except (OSError, ValueError, RuntimeError, subprocess.SubprocessError):
        print(
            'Runtime verification or installation failed; no service was started.', file=sys.stderr
        )
        return 1
    print('Verified runtime: ' + release.name)
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
