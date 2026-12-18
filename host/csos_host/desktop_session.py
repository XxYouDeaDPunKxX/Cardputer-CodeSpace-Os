"""Persistent Linux user environment and source profile-before-XFCE launch.

Prepare the environment before starting the private D-Bus session, including
its activated children. This directory is unrelated to the Cardputer Home UI.
Supervisor remains the process owner; this module does not claim readiness.
"""
import argparse
import errno
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

from .desktop_profile import apply

_SKELETON = Path('/etc/skel')


def _paths(state):
    root = Path(state)
    if not root.is_absolute():
        raise ValueError('The desktop state directory must be absolute')
    home = root / 'home'
    return root, {'HOME': home, 'XDG_CONFIG_HOME': home / '.config',
                  'XDG_DATA_HOME': home / '.local/share',
                  'XDG_STATE_HOME': home / '.local/state', 'XDG_CACHE_HOME': home / '.cache'}


def _private_directory(path):
    if path.is_symlink() or not path.is_dir() or (os.name == 'posix' and path.stat().st_mode & 0o077):
        raise ValueError('The desktop state and home directories must be private regular directories')


def _directories(paths):
    # Validate managed intermediate components as well as the final XDG paths.
    return (paths['HOME'], paths['XDG_CONFIG_HOME'], paths['HOME'] / '.local',
            paths['XDG_DATA_HOME'], paths['XDG_STATE_HOME'], paths['XDG_CACHE_HOME'])


def _initialize_home(root, home):
    if home.exists() or home.is_symlink():
        _private_directory(home)
        return
    if not _SKELETON.is_dir():
        raise ValueError('The shipped Linux user skeleton is missing')
    staging = Path(tempfile.mkdtemp(prefix='.home-', dir=root))
    try:
        shutil.copytree(_SKELETON, staging, dirs_exist_ok=True, symlinks=True)
        staging.chmod(0o700)
        try:
            os.rename(staging, home)
        except OSError as error:
            if error.errno not in (errno.EEXIST, errno.ENOTEMPTY):
                raise
            _private_directory(home)  # A concurrent completed home wins.
    finally:
        if staging.exists():
            if staging.resolve().parent != root.resolve():
                raise ValueError('Invalid desktop staging cleanup path')
            shutil.rmtree(staging)
    _private_directory(home)


def prepare_environment(state, base):
    """Return a child environment; never change the IDE/parent's home or files."""
    root, paths = _paths(state)
    if root.is_symlink():
        raise ValueError('The desktop state directory cannot be a symlink')
    root.mkdir(mode=0o700, parents=True, exist_ok=True)
    _private_directory(root)
    _initialize_home(root, paths['HOME'])
    for path in _directories(paths):
        if path.is_symlink():
            raise ValueError('A managed desktop user directory cannot be a symlink')
        path.mkdir(mode=0o700, parents=True, exist_ok=True)
        if not path.is_dir():
            raise ValueError('Invalid managed desktop user directory')
    user_bin = str(paths['HOME'] / '.local/bin')
    search = [part for part in base.get('PATH', os.defpath).split(os.pathsep) if part != user_bin]
    return {**base, **{key: str(path) for key, path in paths.items()},
            'PATH': os.pathsep.join((user_bin, *search))}


def launch(state, assets):
    """Exec the existing desktop inside caller-owned prepared X/D-Bus context."""
    root, paths = _paths(state)
    _private_directory(root)
    _private_directory(paths['HOME'])
    environment = os.environ.copy()
    for key, path in paths.items():
        if environment.get(key) != str(path):
            raise ValueError('The desktop environment must be prepared before starting D-Bus')
    for path in _directories(paths):
        if not path.is_dir() or path.is_symlink():
            raise ValueError('Invalid managed desktop user directory')
    if not environment.get('DBUS_SESSION_BUS_ADDRESS') or not environment.get('DISPLAY'):
        raise ValueError('An owned display and private D-Bus session are required')
    apply(assets, paths['HOME'], paths['XDG_CONFIG_HOME'])
    preference = paths['XDG_CONFIG_HOME'] / 'cardputer-codespace-os/gtk-overlay-scrolling'
    if 'GTK_OVERLAY_SCROLLING' not in environment and preference.is_file():
        value = preference.read_text(encoding='utf-8').strip()
        if value not in ('0', '1'):
            raise ValueError('The saved overlay preference is invalid')
        environment['GTK_OVERLAY_SCROLLING'] = value
    os.execve('/usr/bin/startxfce4', ['/usr/bin/startxfce4'], environment)


def main(argv=None):
    parser = argparse.ArgumentParser(description='Launch the existing managed Linux desktop session')
    parser.add_argument('--state', type=Path, required=True)
    parser.add_argument('--assets', type=Path, default=Path(__file__).resolve().parents[2] / 'desktop')
    args = parser.parse_args(argv)
    if sys.platform != 'linux':
        print('The desktop session requires Linux/XFCE.', file=sys.stderr)
        return 2
    try:
        launch(args.state, args.assets)
    except (OSError, ValueError, RuntimeError, subprocess.SubprocessError):
        print('The managed Linux desktop session could not start.', file=sys.stderr)
        return 1
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
