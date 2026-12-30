"""Identified source startup, native process seams and real snapshot/files."""
from contextlib import nullcontext, redirect_stdout, redirect_stderr
import io
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

from csos_host import desktop_session, provision, runtime_install as runtime, supervision
import runtime_install_test


class StartupTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.fixture = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.fixture.cleanup)
        cls.base = Path(cls.fixture.name)
        cls.source = cls.base / 'source'
        root = Path(__file__).resolve().parents[2]
        shutil.copytree(root / 'host', cls.source / 'host', ignore=shutil.ignore_patterns('__pycache__','*.pyc'))
        shutil.copytree(root / 'desktop', cls.source / 'desktop')
        (cls.source / 'host/requirements.lock').write_text('six==1.17.0\n')
        cls.installed = cls.base / 'installed'
        with patch.object(runtime, '_build_environment', side_effect=runtime_install_test.RuntimeInstallTests.environment), \
             patch.object(runtime, '_exclusive', return_value=nullcontext()):
            cls.release = runtime.install(cls.source, cls.installed)

    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.state = Path(temporary.name) / 'state'
        self.state.mkdir(mode=0o700)
        self.installation=Path(temporary.name)/'installation';self.installation.mkdir(mode=0o700)
        self.run_state=Path(temporary.name)/'run';self.run_state.mkdir(mode=0o700)
        self.installation.joinpath('releases').mkdir()
        # A real release/venv is shared readonly across these start scenarios;
        # only the state pointer and role records belong to each scenario.
        self.release_copy = self.installation / 'releases' / self.release.name
        shutil.copytree(self.release, self.release_copy)
        (self.installation / 'active-release.json').write_bytes((self.installed / 'active-release.json').read_bytes())
        provision.provision(self.state, {'CSOS_BRIDGE_USER':'fixture-user','CSOS_BRIDGE_PASSWORD':'fixture-basic',
            'CSOS_CXL_PIN':'fixture-pin','CSOS_GH_TOKEN':'fixture-management','CSOS_GH_TOKEN_NO_EXPIRY':'1'})
        self.parent_home = self.state.parent / 'ide-home'; self.parent_home.mkdir()
        (self.parent_home / '.bashrc').write_text('operator IDE shell')
        skeleton = self.state.parent / 'image-skeleton'; skeleton.mkdir()
        (skeleton / '.bashrc').write_text('shipped image defaults')
        template = patch.object(desktop_session,'_SKELETON',skeleton)
        template.start();self.addCleanup(template.stop)
        self.base_env = {'HOME':str(self.parent_home),'PATH':'fixture-native-path','PULSE_SERVER':'unix:/fixture-pulse',
            'GH_TOKEN':'fixture-ambient','CSOS_GH_TOKEN':'fixture-provision','CSOS_BRIDGE_PASSWORD':'fixture-basic',
            'PYTHONHOME':'fixture-foreign-python','OPERATOR_FIXTURE':'preserved'}
        self.environments = []
        self.commands = []
        self.native_failure = None
        self.live = {'pid':12345,'start':'98765','command':str(self.run_state / 'supervisord.conf')}
        for target, options in (
            ('_observed_instance',{'side_effect':lambda *args:dict(self.live)}),
        ):
            patched=patch.object(supervision,target,create=True,**options);patched.start();self.addCleanup(patched.stop)
        self.original_run = subprocess.run
        locking=patch.object(runtime,'_exclusive',return_value=nullcontext())
        locking.start();self.addCleanup(locking.stop)
        native=patch.object(subprocess,'run',side_effect=self.native)
        self.native_run=native.start();self.addCleanup(native.stop)
        # Keep actual runtime's subprocess metadata verification independent of
        # the narrow native-command seam below.

    def native(self, command, **options):
        if '-I' in command:
            return self.original_run(command,**options)
        if command[0] not in ('/usr/bin/supervisord','/usr/bin/supervisorctl','xauth',str(runtime.environment_python(self.release_copy))):
            raise AssertionError('Unexpected native startup command')
        self.commands.append(command)
        if command[0] == '/usr/bin/supervisorctl':
            return subprocess.CompletedProcess(command,0,str(self.live['pid'])+'\n','')
        observed={key:options['env'].get(key) for key in ('HOME','XDG_CONFIG_HOME','DISPLAY','XAUTHORITY',
            'PYTHONPATH','PYTHONDONTWRITEBYTECODE','PYTHONSAFEPATH','PULSE_SERVER','OPERATOR_FIXTURE')}
        self.environments.append(observed)
        for key in ('GH_TOKEN','GITHUB_TOKEN','CSOS_GH_TOKEN','CSOS_BRIDGE_PASSWORD','PYTHONHOME'):
            self.assertNotIn(key,options['env'])
        if command[0] == self.native_failure:
            if command[0] == '/usr/bin/supervisord' and hasattr(options.get('stdout'),'write'):
                options['stdout'].write('fixture native Supervisor configuration rejection\n')
            raise subprocess.CalledProcessError(1,command)
        if command[0] == 'xauth':
            Path(command[2]).write_text('fixture native Xauthority')
        if command[0] == '/usr/bin/supervisord':
            (self.run_state / 'supervisord.pid').write_text(str(self.live['pid']))
            (self.run_state / 'supervisor.sock').write_text('fixture native socket metadata seam')
        return subprocess.CompletedProcess(command,0,'','')

    def start(self):
        return supervision.start(self.source,self.state,self.base_env,
                                 installation=self.installation,run_state=self.run_state)

    def test_first_start_uses_prepared_child_environment_and_reuses_identified_tree(self):
        parent = dict(self.base_env)
        result = self.start()
        self.assertEqual(result, {'started':True,'pid':12345,'release':self.release_copy.name})
        self.assertEqual(self.base_env,parent)
        self.assertEqual([command[0] for command in self.commands],
            [str(runtime.environment_python(self.release_copy)),'xauth','/usr/bin/supervisord','/usr/bin/supervisorctl'])
        child=self.environments[-1]
        self.assertEqual(child['HOME'],str(self.state/'home'))
        self.assertEqual(child['XDG_CONFIG_HOME'],str(self.state/'home/.config'))
        self.assertEqual(child['PYTHONPATH'],str(self.release_copy/'host'))
        self.assertEqual(child['DISPLAY'],':77')
        self.assertEqual(child['XAUTHORITY'],str(self.run_state/'Xauthority'))
        self.assertEqual(child['PYTHONDONTWRITEBYTECODE'],'1')
        self.assertEqual(child['PYTHONSAFEPATH'],'1')
        self.assertEqual(child['PULSE_SERVER'],'unix:/fixture-pulse')
        homefile=self.state/'home/operator-file';homefile.write_text('operator document')
        authority=(self.run_state/'Xauthority').read_bytes()
        self.commands.clear()
        self.assertEqual(self.start(),
                         {'started':False,'pid':12345,'release':self.release_copy.name})
        self.assertEqual([command[0] for command in self.commands],['/usr/bin/supervisorctl'])
        self.assertEqual((self.run_state/'Xauthority').read_bytes(),authority)
        self.assertEqual(homefile.read_text(),'operator document')
        self.assertEqual((self.parent_home/'.bashrc').read_text(),'operator IDE shell')

    def test_unresolved_existing_markers_refuse_before_native_or_home_changes(self):
        (self.run_state/'supervisord.pid').write_text('uncertain owner')
        with self.assertRaises((ValueError,RuntimeError,OSError)):
            self.start()
        self.assertEqual((self.run_state/'supervisord.pid').read_text(),'uncertain owner')
        self.assertFalse((self.state/'home').exists())
        self.assertEqual(self.commands,[])

    def test_failed_audio_or_xauth_never_starts_supervisor_or_publishes_instance(self):
        for failure in (str(runtime.environment_python(self.release_copy)),'xauth'):
            self.native_failure=failure;self.commands.clear()
            with self.subTest(failure=failure),self.assertRaises(subprocess.SubprocessError):
                self.start()
            self.assertNotIn('/usr/bin/supervisord',[command[0] for command in self.commands])
            self.assertFalse((self.run_state/'supervisor-instance.json').exists())
            self.assertFalse((self.run_state/'supervisord.pid').exists())

    def test_changed_process_identity_or_config_cannot_reuse_old_instance(self):
        self.start()
        for field,value in (('start','other-process'),('pid',23456),('command','/other/config')):
            original=dict(self.live);self.live[field]=value
            with self.subTest(field=field),self.assertRaises((ValueError,RuntimeError)):
                self.start()
            self.live=original
        record=self.run_state/'supervisor-instance.json';before=record.read_bytes()
        value=json.loads(before);value['version']=True;record.write_text(json.dumps(value))
        with self.assertRaises((ValueError,RuntimeError)):
            self.start()
        record.write_bytes(before)
        config=self.run_state/'supervisord.conf';original=config.read_bytes();config.write_bytes(original+b'\n# operator change')
        with self.assertRaises((ValueError,RuntimeError)):
            self.start()

    def test_missing_role_refuses_before_native_start(self):
        (self.state/'bridge.json').unlink()
        with self.assertRaises((ValueError,OSError)):
            self.start()
        self.assertEqual(self.commands,[])

    def test_cli_missing_configuration_reports_not_configured_without_starting_native_programs(self):
        (self.state/'bridge.json').unlink()
        output=io.StringIO()
        with patch.object(sys,'platform','linux'),redirect_stdout(output),redirect_stderr(output):
            code=supervision.main(['--source',str(self.source),'--state',str(self.state),
                                   '--installation',str(self.installation),'--runtime',str(self.run_state)])
        self.assertEqual(code,0)
        self.assertIn('not configured',output.getvalue().lower())
        self.assertNotIn('ready',output.getvalue().lower())
        self.assertEqual(self.commands,[])

    def test_cli_invalid_configuration_remains_a_failure_without_native_programs(self):
        (self.state/'bridge.json').write_text('{invalid fixture record')
        output=io.StringIO()
        with patch.object(sys,'platform','linux'),redirect_stdout(output),redirect_stderr(output):
            code=supervision.main(['--source',str(self.source),'--state',str(self.state),
                                   '--installation',str(self.installation),'--runtime',str(self.run_state)])
        self.assertEqual(code,1)
        self.assertNotIn('not configured',output.getvalue().lower())
        self.assertEqual(self.commands,[])

    def test_native_supervisor_pid_uses_its_default_umask_inside_private_state(self):
        # Supervisor4.2.5 writes its PID using ordinary open(...,'w'), with
        # default umask022. It is not a private secret/instance JSON record.
        (self.run_state/'supervisord.pid').write_text('12345\n')
        with patch.object(supervision.os,'name','posix'):
            self.assertEqual(supervision._native_pid(self.run_state),12345)

    def test_scope_without_supervisor_retains_ownership_before_home_or_native_start(self):
        marker=self.run_state/'desktop-scope.json';marker.write_text('unproved detached session')
        with self.assertRaises((ValueError,RuntimeError,OSError)):
            self.start()
        self.assertEqual(marker.read_text(),'unproved detached session')
        self.assertFalse((self.state/'home').exists())
        self.assertEqual(self.commands,[])

    def test_running_installer_blocks_start_before_any_home_or_native_process(self):
        with patch.object(runtime,'_exclusive',side_effect=BlockingIOError('fixture installation owns lock')):
            with self.assertRaises(BlockingIOError):
                self.start()
        self.assertEqual(self.commands,[])
        self.assertFalse((self.state/'home').exists())

    def test_failed_identity_publication_leaves_unresolved_owner_for_explicit_cleanup(self):
        write=supervision._write
        def fail_identity(path,text):
            if path.name=='supervisor-instance.json':raise OSError('fixture identity write failure')
            return write(path,text)
        with patch.object(supervision,'_write',side_effect=fail_identity):
            with self.assertRaises(OSError):
                self.start()
        self.assertTrue((self.run_state/'supervisord.pid').exists())
        self.assertFalse((self.run_state/'supervisor-instance.json').exists())
        self.commands.clear()
        with self.assertRaises((ValueError,RuntimeError,OSError)):
            self.start()
        self.assertEqual(self.commands,[])

    def test_source_drift_refuses_before_changing_existing_operator_files(self):
        path=self.source/'host/csos_host/__init__.py';before=path.read_bytes()
        try:
            path.write_bytes(before+b'\n# fixture uninstalled checkout drift\n')
            with self.assertRaises(ValueError):
                self.start()
        finally:path.write_bytes(before)
        self.assertFalse((self.state/'home').exists())
        self.assertEqual(self.commands,[])

    def test_cli_reports_observed_start_without_readiness_or_credential_values(self):
        output=io.StringIO()
        with patch.object(sys,'platform','linux'),patch.dict(os.environ,self.base_env,clear=True), \
             redirect_stdout(output),redirect_stderr(output):
            code=supervision.main(['--source',str(self.source),'--state',str(self.state),
                                   '--installation',str(self.installation),'--runtime',str(self.run_state)])
        self.assertEqual(code,0)
        self.assertEqual(json.loads(output.getvalue())['pid'],12345)
        self.assertNotIn('ready',output.getvalue().lower())
        self.assertNotIn('fixture-',output.getvalue())

    def test_native_supervisor_rejection_is_kept_in_private_local_startup_log(self):
        self.native_failure='/usr/bin/supervisord'
        with self.assertRaises(subprocess.SubprocessError):
            self.start()
        log=self.state/'logs/startup.log'
        self.assertTrue(log.is_file(),'Native Supervisor rejection was discarded')
        self.assertIn('native Supervisor configuration rejection',log.read_text())
        self.assertFalse((self.run_state/'supervisor-instance.json').exists())


if __name__ == '__main__':
    unittest.main()
