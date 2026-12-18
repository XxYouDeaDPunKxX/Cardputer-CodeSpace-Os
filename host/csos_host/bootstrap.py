"""Source create/start hooks, using only the verified release interpreter."""
import argparse
import os
from pathlib import Path
import subprocess
import sys

from . import runtime_install as runtime
from . import host_paths


def execute(action, source, state, environ, *, installation=None, run_state=None):
    if action not in ('create', 'start'):
        raise ValueError('Unknown host lifecycle action')
    source = Path(source).resolve()
    paths = host_paths.select(state,installation=installation,run_state=run_state)
    host_paths.prepare_run(paths)
    release = (runtime.install(source,paths.installation,service_state=paths.run)
               if action == 'create' else runtime.check(source,paths.installation))
    environment = {**environ, 'PYTHONPATH': str(release / 'host'),
                   'PYTHONSAFEPATH': '1', 'PYTHONDONTWRITEBYTECODE': '1'}
    environment.pop('PYTHONHOME', None)
    module = 'csos_host.provision' if action == 'create' else 'csos_host.supervision'
    command = [str(runtime.environment_python(release)), '-B', '-m', module]
    if action == 'start':
        command.extend(['--source', str(source)])
    command.extend(['--state', str(paths.state)])
    if action == 'start':
        command.extend(['--installation',str(paths.installation),'--runtime',str(paths.run)])
    subprocess.run(command, env=environment, check=True)


def main(argv=None):
    parser = argparse.ArgumentParser(description='Install or start the identified CS OS environment')
    parser.add_argument('action', choices=('create', 'start'))
    parser.add_argument('--source', type=Path, required=True)
    parser.add_argument('--state', type=Path, required=True)
    parser.add_argument('--installation', type=Path)
    parser.add_argument('--runtime', type=Path)
    args = parser.parse_args(argv)
    if sys.platform != 'linux':
        print('The host environment requires Linux.', file=sys.stderr)
        return 2
    try:
        execute(args.action,args.source,args.state,os.environ,
                installation=args.installation,run_state=args.runtime)
    except (OSError, ValueError, RuntimeError, subprocess.SubprocessError):
        print('Host installation or startup failed.', file=sys.stderr)
        return 1
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
