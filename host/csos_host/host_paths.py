"""Separate persistent operator data, container installation and volatile IPC."""
from dataclasses import dataclass
import hashlib
import os
from pathlib import Path
import stat
import subprocess


@dataclass(frozen=True)
class Paths:
    state: Path
    installation: Path
    run: Path


def _uid():
    return os.getuid()


def _user_home():
    import pwd
    return Path(pwd.getpwuid(_uid()).pw_dir)


def select(state, *, installation=None, run_state=None):
    state = Path(state).absolute()
    if state.is_symlink() or (state.exists() and not state.is_dir()):
        raise ValueError('The persistent state entry must be a regular directory')
    identity = hashlib.sha256(str(state.resolve()).encode('utf-8')).hexdigest()[:32]
    installed = (Path(installation).absolute() if installation is not None else
                 _user_home() / '.local/share/cardputer-codespace-os' / identity)
    run = (Path(run_state).absolute() if run_state is not None else
           Path('/run/cardputer-codespace-os').absolute() / (str(_uid()) + '-' + identity))
    return Paths(state, installed, run)


def _filesystem(path):
    return subprocess.check_output(['/usr/bin/stat', '-f', '--format=%T', '--', str(path)],
                                   text=True, stderr=subprocess.PIPE, timeout=3).strip()


def _private(path):
    info = path.lstat()
    if (not stat.S_ISDIR(info.st_mode) or info.st_uid != _uid() or
            (os.name == 'posix' and info.st_mode & 0o077)):
        raise ValueError('The native runtime directory must be private and owned by this user')


def prepare_run(paths):
    """Require volatile native storage; never erase an unresolved live owner."""
    run = paths.run
    exists = run.exists() or run.is_symlink()
    if exists:
        _private(run)
    if _filesystem(run if exists else run.parent) != 'tmpfs':
        raise ValueError('The host control directory requires native tmpfs storage')
    # Do not create a missing shared mount base or chmod an existing directory.
    run.mkdir(mode=0o700, exist_ok=True)
    _private(run)
