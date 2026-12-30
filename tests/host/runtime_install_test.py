"""A release runs its own snapshot; failed updates retain the previous one."""
import contextlib
import importlib.metadata
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest
from unittest.mock import patch
import venv

from csos_host import runtime_install as runtime


class RuntimeInstallTests(unittest.TestCase):
    def setUp(self):
        self.temporary=tempfile.TemporaryDirectory()
        self.addCleanup(self.temporary.cleanup)
        base=Path(self.temporary.name);self.source=base/'checkout';self.state=base/'state'
        package=self.source/'host/csos_host';package.mkdir(parents=True)
        (package/'__init__.py').write_text('VALUE=17\n',encoding='utf-8')
        (self.source/'host/requirements.lock').write_text('six==1.17.0\n',encoding='utf-8')
        # PC tests replace only the external download/build. The result is a real
        # isolated Python with a real installed distribution and executable code.
        self.builder=patch.object(runtime,'_build_environment',side_effect=self.environment)
        self.build=self.builder.start();self.addCleanup(self.builder.stop)
        if os.name!='posix':
            locker=patch.object(runtime,'_exclusive',return_value=contextlib.nullcontext())
            locker.start();self.addCleanup(locker.stop)

    @staticmethod
    def environment(release):
        destination=release/'venv'
        venv.EnvBuilder(with_pip=False).create(destination)
        python=runtime.environment_python(release)
        site=Path(subprocess.check_output([str(python),'-I','-c',
                  'import sysconfig;print(sysconfig.get_path("purelib"))'],text=True).strip())
        distribution=importlib.metadata.distribution('six')
        for item in distribution.files:
            if '__pycache__' in str(item):continue
            target=site/str(item);target.parent.mkdir(parents=True,exist_ok=True)
            shutil.copyfile(distribution.locate_file(item),target)

    def run_release(self,release):
        env=os.environ.copy();env['PYTHONPATH']=str(release/'host');env['PYTHONDONTWRITEBYTECODE']='1'
        return subprocess.check_output([str(runtime.environment_python(release)),'-B','-c',
                                       'from csos_host import VALUE;print(VALUE)'],env=env,text=True).strip()

    def test_snapshot_executes_and_repeat_preserves_environment(self):
        release=runtime.install(self.source,self.state)
        self.assertEqual(self.run_release(release),'17')
        self.assertEqual(runtime.check(self.source,self.state),release)
        self.assertEqual(runtime.install(self.source,self.state),release)
        self.assertEqual(self.build.call_count,1)
        self.assertEqual(release.parent,self.state/'releases')
        self.assertEqual(len(release.name),64)
        self.assertFalse((release/'.git').exists())

    def test_checkout_change_requires_explicit_install_and_old_code_stays_identifiable(self):
        old=runtime.install(self.source,self.state)
        (self.source/'host/csos_host/__init__.py').write_text('VALUE=23\n',encoding='utf-8')
        with self.assertRaises(ValueError):runtime.check(self.source,self.state)
        self.assertEqual(self.run_release(old),'17')
        new=runtime.install(self.source,self.state)
        self.assertNotEqual(old,new);self.assertEqual(self.run_release(new),'23')
        self.assertEqual(self.run_release(old),'17')

    def test_failed_environment_keeps_previous_active_release_and_secrets(self):
        old=runtime.install(self.source,self.state)
        config=self.state/'operator.json';config.write_text('{"fixture":"preserve"}')
        before=(self.state/'active-release.json').read_bytes()
        (self.source/'host/csos_host/__init__.py').write_text('VALUE=23\n',encoding='utf-8')
        with patch.object(runtime,'_build_environment',side_effect=OSError('fixture build failure')):
            with self.assertRaises(OSError):runtime.install(self.source,self.state)
        self.assertEqual((self.state/'active-release.json').read_bytes(),before)
        self.assertEqual(self.run_release(old),'17')
        self.assertEqual(config.read_text(),'{"fixture":"preserve"}')

    def test_failed_pointer_publication_keeps_previous_release_and_retry_uses_verified_candidate(self):
        old=runtime.install(self.source,self.state)
        before=(self.state/'active-release.json').read_bytes()
        (self.source/'host/csos_host/__init__.py').write_text('VALUE=23\n',encoding='utf-8')
        replace=os.replace
        def fail_pointer(source,target):
            if Path(target).name=='active-release.json':raise OSError('fixture pointer failure')
            return replace(source,target)
        with patch.object(runtime.os,'replace',side_effect=fail_pointer):
            with self.assertRaises(OSError):runtime.install(self.source,self.state)
        self.assertEqual((self.state/'active-release.json').read_bytes(),before)
        self.assertEqual(self.run_release(old),'17')
        builds=self.build.call_count
        self.assertEqual(self.run_release(runtime.install(self.source,self.state)),'23')
        self.assertEqual(self.build.call_count,builds)

    def test_live_or_unresolved_supervisor_ownership_blocks_changes(self):
        release=runtime.install(self.source,self.state)
        before=(self.state/'active-release.json').read_bytes()
        (self.state/'supervisord.pid').write_text(str(os.getpid()))
        (self.source/'host/csos_host/__init__.py').write_text('VALUE=23\n',encoding='utf-8')
        with self.assertRaises(RuntimeError):runtime.install(self.source,self.state)
        self.assertEqual((self.state/'active-release.json').read_bytes(),before)
        self.assertEqual(self.run_release(release),'17')
        (self.state/'supervisord.pid').write_text('unresolved')
        with self.assertRaises(RuntimeError):runtime.install(self.source,self.state)

    def test_separate_native_service_state_blocks_installation_before_build_or_activation(self):
        service=Path(self.temporary.name)/'native-runtime'
        service.mkdir(mode=0o700)
        marker=service/'supervisord.pid';marker.write_text('unresolved native owner')
        with self.assertRaises(RuntimeError):
            runtime.install(self.source,self.state,service_state=service)
        self.assertEqual(marker.read_text(),'unresolved native owner')
        self.assertEqual(self.build.call_count,0)
        self.assertFalse((self.state/'active-release.json').exists())

    def test_retained_desktop_scope_prevents_updates_even_without_a_supervisor_pid(self):
        self.state.mkdir(mode=0o700)
        marker=self.state/'desktop-scope.json';marker.write_text('unproved detached agents')
        with self.assertRaises(RuntimeError):
            runtime.install(self.source,self.state)
        self.assertEqual(marker.read_text(),'unproved detached agents')
        self.assertEqual(self.build.call_count,0)
        self.assertFalse((self.state/'active-release.json').exists())

    def test_snapshot_or_environment_drift_cannot_pass_check_or_repeat_install(self):
        release=runtime.install(self.source,self.state)
        extra=release/'host/csos_host/hidden_extension.py';extra.write_text('STALE=True')
        with self.assertRaises(ValueError):runtime.check(self.source,self.state)
        with self.assertRaises(ValueError):runtime.install(self.source,self.state)
        extra.unlink()
        python=runtime.environment_python(release)
        metadata=Path(subprocess.check_output([str(python),'-I','-c',
            'import importlib.metadata as m;d=m.distribution("six");print(next(d.locate_file(p) for p in d.files if p.name=="METADATA"))'],text=True).strip())
        metadata.write_text(metadata.read_text().replace('Version: 1.17.0','Version: 0.0.0'))
        with self.assertRaises(ValueError):runtime.check(self.source,self.state)
        with self.assertRaises(ValueError):runtime.install(self.source,self.state)

    def test_duplicate_manifest_cannot_redirect_active_release(self):
        runtime.install(self.source,self.state)
        path=self.state/'active-release.json'
        path.write_text('{"version":1,"release":"../escape","release":"other"}')
        with self.assertRaises(ValueError):runtime.check(self.source,self.state)

    def test_installed_bytecode_residue_cannot_bypass_source_verification(self):
        release=runtime.install(self.source,self.state)
        cache=release/'host/csos_host/__pycache__';cache.mkdir()
        (cache/'__init__.cpython-312.pyc').write_bytes(b'old runtime residue')
        with self.assertRaises(ValueError):runtime.check(self.source,self.state)

    def test_checkout_changes_during_build_do_not_activate_a_mixed_update(self):
        old=runtime.install(self.source,self.state)
        (self.source/'host/csos_host/__init__.py').write_text('VALUE=23\n',encoding='utf-8')
        def editing_builder(release):
            self.environment(release)
            (self.source/'host/csos_host/__init__.py').write_text('VALUE=99\n',encoding='utf-8')
        before=(self.state/'active-release.json').read_bytes()
        with patch.object(runtime,'_build_environment',side_effect=editing_builder):
            with self.assertRaises(ValueError):runtime.install(self.source,self.state)
        self.assertEqual((self.state/'active-release.json').read_bytes(),before)
        self.assertEqual(self.run_release(old),'17')

    def test_unpinned_or_duplicate_dependencies_do_not_activate(self):
        for text in ('six\n','six==1.17.0\nSIX==1.17.0\n','six>=1\n','-r other.lock\n',''):
            (self.source/'host/requirements.lock').write_text(text)
            with self.subTest(text=text),self.assertRaises(ValueError):runtime.install(self.source,self.state)
            self.assertFalse((self.state/'active-release.json').exists())
        self.assertEqual(self.build.call_count,0)

    @unittest.skipUnless(os.name=='posix','Linux symlink and native flock contract')
    def test_symlink_source_and_parallel_installer_are_refused(self):
        self.state.mkdir(mode=0o700)
        with runtime._exclusive(self.state):
            with self.assertRaises(OSError):runtime.install(self.source,self.state)
        (self.source/'host/csos_host/link.py').symlink_to('/etc/passwd')
        with self.assertRaises(ValueError):runtime.install(self.source,self.state)


if __name__=='__main__':unittest.main()
