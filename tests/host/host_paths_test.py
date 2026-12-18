"""Storage lifetimes at their filesystem interface, not source-text checks."""
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from csos_host import host_paths


class HostPathsTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory(); self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name); self.state = self.root / 'persistent'
        self.home = self.root / 'container-user'; self.home.mkdir()
        self.run_state = self.root / 'transient'; self.installation = self.root / 'installation'
        home = patch.object(host_paths, '_user_home', return_value=self.home)
        home.start(); self.addCleanup(home.stop)
        uid = patch.object(host_paths, '_uid', return_value=os.getuid() if hasattr(os, 'getuid') else 0)
        uid.start(); self.addCleanup(uid.stop)

    def test_default_paths_keep_user_data_separate_from_container_install_and_runtime(self):
        with patch.dict(os.environ, {'HOME': str(self.state / 'home')}):
            paths = host_paths.select(self.state)
        self.assertEqual(paths.state, self.state)
        self.assertTrue(paths.installation.is_relative_to(self.home / '.local/share/cardputer-codespace-os'))
        self.assertEqual(paths.run.parent, Path('/run/cardputer-codespace-os').absolute())
        # A long state path cannot make the native private D-Bus socket exceed
        # Linux's sockaddr_un path capacity. This is the actual consumer path.
        self.assertLess(len(str(paths.run / '.desktop-scope-12345678/bus').encode()), 108)
        self.assertFalse(self.state.exists(), 'Pure selection created persistent state')
        self.assertFalse(paths.installation.exists(), 'Pure selection created an installation')

    def test_state_identity_is_stable_across_aliases_and_separates_different_hosts(self):
        first = host_paths.select(self.state)
        alias = host_paths.select(self.root / 'unused/../persistent')
        other = host_paths.select(self.root / 'other-persistent')
        self.assertEqual(first.installation, alias.installation)
        self.assertEqual(first.run, alias.run)
        self.assertNotEqual(first.installation, other.installation)
        self.assertNotEqual(first.run, other.run)

    def test_explicit_qualification_paths_keep_original_state_entry_and_do_not_create_files(self):
        paths = host_paths.select(self.state, installation=self.installation, run_state=self.run_state)
        self.assertEqual((paths.state, paths.installation, paths.run),
                         (self.state, self.installation, self.run_state))
        self.assertFalse(self.run_state.exists())
        self.assertFalse(self.installation.exists())

    def test_nonvolatile_filesystem_refuses_before_creating_runtime_or_changing_data(self):
        paths = host_paths.select(self.state, installation=self.installation, run_state=self.run_state)
        sentinel = self.root / 'operator-file'; sentinel.write_text('keep this')
        with patch.object(host_paths, '_filesystem', return_value='ext2/ext3'), self.assertRaises(ValueError):
            host_paths.prepare_run(paths)
        self.assertFalse(self.run_state.exists())
        self.assertFalse(self.state.exists())
        self.assertEqual(sentinel.read_text(), 'keep this')

    def test_private_runtime_reentry_preserves_unresolved_lifetime_records(self):
        paths = host_paths.select(self.state, installation=self.installation, run_state=self.run_state)
        with patch.object(host_paths, '_filesystem', return_value='tmpfs'):
            host_paths.prepare_run(paths)
            marker = self.run_state / 'desktop-scope.json'; marker.write_text('unresolved native session')
            host_paths.prepare_run(paths)
        self.assertEqual(marker.read_text(), 'unresolved native session')
        if os.name == 'posix': self.assertEqual(self.run_state.stat().st_mode & 0o777, 0o700)
        self.assertFalse(self.state.exists())

    def test_foreign_runtime_owner_is_refused_without_chmod_or_record_removal(self):
        self.run_state.mkdir(mode=0o700); marker = self.run_state / 'desktop-scope.json'; marker.write_text('keep this')
        paths = host_paths.select(self.state, installation=self.installation, run_state=self.run_state)
        before = self.run_state.stat().st_mode
        with patch.object(host_paths, '_uid', return_value=self.run_state.stat().st_uid + 1), \
             patch.object(host_paths, '_filesystem', return_value='tmpfs'), self.assertRaises(ValueError):
            host_paths.prepare_run(paths)
        self.assertEqual(marker.read_text(), 'keep this')
        self.assertEqual(self.run_state.stat().st_mode, before)

    @unittest.skipUnless(os.name == 'posix', 'Native Linux private-directory and symlink metadata')
    def test_unsafe_runtime_mode_or_symlink_state_cannot_be_repaired_implicitly(self):
        self.run_state.mkdir(mode=0o755)
        self.run_state.chmod(0o755)  # Deliberate unsafe fixture, independent of the inherited umask.
        paths = host_paths.select(self.state, installation=self.installation, run_state=self.run_state)
        with patch.object(host_paths, '_filesystem', return_value='tmpfs'), self.assertRaises(ValueError):
            host_paths.prepare_run(paths)
        self.assertEqual(self.run_state.stat().st_mode & 0o777, 0o755)
        target = self.root / 'operator-directory'; target.mkdir()
        self.state.symlink_to(target, target_is_directory=True)
        with self.assertRaises(ValueError):
            host_paths.select(self.state)
        self.assertEqual(list(target.iterdir()), [])

    @unittest.skipUnless(os.name == 'posix', 'Actual GNU stat filesystem consumer')
    def test_actual_native_filesystem_consumer_observes_tmpfs(self):
        self.assertEqual(host_paths._filesystem(Path('/dev/shm')), 'tmpfs')


if __name__ == '__main__':
    unittest.main()
