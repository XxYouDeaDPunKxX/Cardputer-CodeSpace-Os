"""Create/start hooks execute a checked release, with real files and venvs."""
from contextlib import nullcontext, redirect_stderr
import io
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

from csos_host import bootstrap, host_paths, runtime_install as runtime
import runtime_install_test


class BootstrapTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory(); self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name); self.source = self.root / 'source with spaces'
        self.state = self.root / 'state'; package = self.source / 'host/csos_host'
        self.installation = self.root / 'installation'; self.run_state = self.root / 'runtime'
        package.mkdir(parents=True)
        (package / '__init__.py').write_text('')
        (self.source / 'host/requirements.lock').write_text('six==1.17.0\n')
        # Executable command boundary fixtures, not substitutes for role or
        # native-tree tests: prove which snapshot/environment is actually run.
        program = '''import json,os,sys
from pathlib import Path
state=Path(sys.argv[sys.argv.index('--state')+1])
state.mkdir(mode=0o700,parents=True,exist_ok=True)
state.joinpath(Path(__file__).stem+'-observed.json').write_text(json.dumps({
    'module':__file__, 'python':sys.executable, 'args':sys.argv[1:],
    'path':os.environ.get('PYTHONPATH'), 'home_override':'PYTHONHOME' in os.environ,
    'safe':os.environ.get('PYTHONSAFEPATH'),
    'credential_received':os.environ.get('CSOS_BRIDGE_PASSWORD')=='fixture-bootstrap-credential'}))
raise SystemExit(int(os.environ.get('CSOS_FIXTURE_EXIT','0')))
'''
        for name in ('provision', 'supervision'):
            (package / (name + '.py')).write_text(program)
        builder = patch.object(runtime, '_build_environment', side_effect=runtime_install_test.RuntimeInstallTests.environment)
        builder.start(); self.addCleanup(builder.stop)
        if os.name != 'posix':
            locker = patch.object(runtime, '_exclusive', return_value=nullcontext())
            locker.start(); self.addCleanup(locker.stop)
        self.environment = {**os.environ, 'PYTHONHOME': 'fixture-foreign-python',
                            'PYTHONPATH': 'fixture-foreign-source',
                            'CSOS_BRIDGE_PASSWORD': 'fixture-bootstrap-credential'}
        filesystem = patch.object(host_paths, '_filesystem', return_value='tmpfs')
        filesystem.start(); self.addCleanup(filesystem.stop)
        uid = patch.object(host_paths, '_uid', return_value=os.getuid() if hasattr(os,'getuid') else 0)
        uid.start(); self.addCleanup(uid.stop)

    def execute(self, action):
        return bootstrap.execute(action,self.source,self.state,self.environment,
                                 installation=self.installation,run_state=self.run_state)

    def observed(self, name):
        return json.loads((self.state / (name + '-observed.json')).read_text())

    def test_create_installs_and_executes_its_own_snapshot_with_provisioning_inputs(self):
        self.execute('create')
        release = runtime.check(self.source, self.installation)
        seen = self.observed('provision')
        self.assertEqual(Path(seen['module']), release / 'host/csos_host/provision.py')
        self.assertEqual(Path(seen['python']), runtime.environment_python(release))
        self.assertEqual(seen['args'], ['--state', str(self.state)])
        self.assertEqual(seen['path'], str(release / 'host'))
        self.assertFalse(seen['home_override'])
        self.assertEqual(seen['safe'], '1')
        self.assertTrue(seen['credential_received'])

    def test_start_checks_source_identity_before_executing_without_installing_changes(self):
        runtime.install(self.source, self.installation)
        self.execute('start')
        seen = self.observed('supervision')
        self.assertEqual(seen['args'], ['--source', str(self.source), '--state', str(self.state),
            '--installation',str(self.installation),'--runtime',str(self.run_state)])
        before = (self.state / 'supervision-observed.json').read_bytes()
        (self.source / 'host/csos_host/__init__.py').write_text('CHANGED=True\n')
        with self.assertRaises((ValueError, RuntimeError, OSError)):
            self.execute('start')
        self.assertEqual((self.state / 'supervision-observed.json').read_bytes(), before)

    @unittest.skipUnless(os.name == 'posix', 'Native Linux state-directory symlink refusal')
    def test_bootstrap_does_not_resolve_away_the_runtime_state_symlink_guard(self):
        target = self.root / 'foreign-state'; target.mkdir()
        self.state.symlink_to(target, target_is_directory=True)
        with self.assertRaises((ValueError, RuntimeError, OSError)):
            self.execute('create')
        self.assertEqual(list(target.iterdir()), [])

    @unittest.skipUnless(os.name == 'posix', 'Native Linux lifecycle hook command')
    def test_native_hook_arrays_drive_real_bootstrap_cli_and_preserve_operator_files(self):
        runtime.install(self.source, self.installation)
        self.state.mkdir(mode=0o700)
        operator = self.state / 'operator-data'; operator.write_text('keep this')
        native=tempfile.TemporaryDirectory(prefix='csos-hooks-',dir='/dev/shm');self.addCleanup(native.cleanup)
        native_run=Path(native.name)/'runtime'
        root = Path(__file__).resolve().parents[2]
        config = json.loads((root / '.devcontainer/devcontainer.json').read_text())
        self.assertEqual(config['build'], {'dockerfile': 'Dockerfile', 'context': '..'})
        self.assertEqual(config['remoteUser'], 'codespace')
        self.assertEqual(config['forwardPorts'], [8089])
        for key in ('postCreateCommand', 'postStartCommand'):
            command = list(config[key])
            self.assertEqual(command[:4], ['/usr/bin/env', 'PYTHONPATH=host', 'PYTHONSAFEPATH=1', 'python3.12'])
            command[command.index('--source') + 1] = str(self.source)
            command[command.index('--state') + 1] = str(self.state)
            command.extend(['--installation',str(self.installation),'--runtime',str(native_run)])
            env = dict(self.environment, PYTHONPATH=str(root / 'host'), PYTHONSAFEPATH='1')
            env.pop('PYTHONHOME', None)
            # Only the OS executable location and explicit test source/state
            # change. The native hook's module/action/argv execute unchanged.
            subprocess.run([sys.executable, *command[4:]], env=env, cwd=root,
                           capture_output=True, check=True, timeout=30)
        self.assertTrue((self.state / 'provision-observed.json').is_file())
        self.assertTrue((self.state / 'supervision-observed.json').is_file())
        self.assertEqual(operator.read_text(), 'keep this')

    def test_failed_release_command_is_a_sanitized_failure_and_keeps_operator_state(self):
        runtime.install(self.source, self.installation)
        self.state.mkdir(mode=0o700)
        operator = self.state / 'operator-data'; operator.write_text('keep this')
        output = io.StringIO()
        with patch.object(sys, 'platform', 'linux'), \
             patch.dict(os.environ, {**self.environment, 'CSOS_FIXTURE_EXIT': '19'}), redirect_stderr(output):
            self.assertEqual(bootstrap.main(['start', '--source', str(self.source), '--state', str(self.state),
                '--installation',str(self.installation),'--runtime',str(self.run_state)]), 1)
        self.assertEqual(operator.read_text(), 'keep this')
        self.assertNotIn('fixture-', output.getvalue())
        self.assertNotIn('ready', output.getvalue().lower())


if __name__ == '__main__':
    unittest.main()
