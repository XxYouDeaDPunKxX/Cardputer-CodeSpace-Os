"""Persistent Linux user data and source profile-before-exec ordering."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest
from unittest.mock import patch

from csos_host import desktop_session as session


class Executed(BaseException):
    pass


class DesktopSessionTests(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.addCleanup(self.temporary.cleanup)
        self.root = Path(self.temporary.name)
        self.state = self.root / 'product-state'
        self.old = self.root / 'control-plane-home'
        self.old.mkdir()
        (self.old / '.bashrc').write_text('operator control-plane settings')
        self.skeleton = self.root / 'image-skeleton'
        self.skeleton.mkdir()
        (self.skeleton / '.bashrc').write_text('shipped defaults')
        source = patch.object(session, '_SKELETON', self.skeleton)
        source.start()
        self.addCleanup(source.stop)
        self.assets = Path(__file__).parents[2] / 'desktop'
        self.marker = self.state / 'home/.config/cardputer-codespace-os/desktop-profile.json'
        self.commands = []
        self.executions = []
        provider = patch.object(session.subprocess, 'run', side_effect=self.xfconf)
        self.provider = provider.start()
        self.addCleanup(provider.stop)
        executor = patch.object(session.os, 'execve', side_effect=self.execve)
        executor.start()
        self.addCleanup(executor.stop)
        if os.name == 'nt':
            links = patch.object(Path, 'symlink_to')
            links.start()
            self.addCleanup(links.stop)

    def xfconf(self, command, *, check):
        self.commands.append(command)
        self.assertEqual(command[0], 'xfconf-query')
        self.assertTrue(check)
        return subprocess.CompletedProcess(command, 0)

    def execve(self, path, args, environment):
        observed = {key: environment.get(key) for key in
                    ('HOME', 'XDG_CONFIG_HOME', 'GTK_OVERLAY_SCROLLING', 'FIXTURE_PRESERVED')}
        self.executions.append((path, args, observed, self.marker.is_file()))
        raise Executed()

    def environment(self):
        base = {'HOME': str(self.old), 'XDG_CONFIG_HOME': str(self.old / '.config'),
                'DBUS_SESSION_BUS_ADDRESS': 'unix:path=fixture-private-bus', 'DISPLAY': ':177',
                'LANG': 'C.UTF-8', 'FIXTURE_PRESERVED': 'retained'}
        return session.prepare_environment(self.state, base)

    def launch(self, environment):
        with patch.dict(os.environ, environment, clear=True):
            session.launch(self.state, self.assets)

    def test_prepares_existing_absolute_private_user_paths_without_importing_old_home(self):
        base = {'HOME': str(self.old), 'XDG_CONFIG_HOME': str(self.old / '.config'), 'LANG': 'C.UTF-8'}
        before = dict(base)
        env = session.prepare_environment(self.state, base)
        self.assertEqual(base, before)
        self.assertEqual(env['HOME'], str(self.state / 'home'))
        self.assertEqual(env['XDG_CONFIG_HOME'], str(self.state / 'home/.config'))
        self.assertEqual(env['XDG_DATA_HOME'], str(self.state / 'home/.local/share'))
        self.assertEqual(env['XDG_STATE_HOME'], str(self.state / 'home/.local/state'))
        self.assertEqual(env['XDG_CACHE_HOME'], str(self.state / 'home/.cache'))
        self.assertEqual(env['LANG'], 'C.UTF-8')
        for key in ('HOME', 'XDG_CONFIG_HOME', 'XDG_DATA_HOME', 'XDG_STATE_HOME', 'XDG_CACHE_HOME'):
            self.assertTrue(Path(env[key]).is_absolute() and Path(env[key]).is_dir())
        self.assertEqual((self.state / 'home/.bashrc').read_text(), 'shipped defaults')
        self.assertEqual((self.old / '.bashrc').read_text(), 'operator control-plane settings')
        if os.name == 'posix':
            self.assertEqual((self.state / 'home').stat().st_mode & 0o777, 0o700)

    def test_repeat_preserves_user_files_and_preferences(self):
        env = self.environment()
        home = Path(env['HOME'])
        (home / '.bashrc').write_text('operator shell choice')
        (home / 'Desktop').mkdir()
        document = home / 'Desktop/document.txt'
        document.write_text('operator document')
        pref = Path(env['XDG_CONFIG_HOME']) / 'application.ini'
        pref.write_text('operator preference')
        self.assertEqual(self.environment(), env)
        self.assertEqual(document.read_text(), 'operator document')
        self.assertEqual(pref.read_text(), 'operator preference')
        self.assertEqual((home / '.bashrc').read_text(), 'operator shell choice')

    def test_persistent_user_executables_precede_inherited_ide_home(self):
        base = {'PATH': os.pathsep.join((str(self.old / '.local/bin'), '/usr/bin'))}
        original = dict(base)
        expected = str(self.state / 'home/.local/bin') + os.pathsep + base['PATH']
        first = session.prepare_environment(self.state, base)
        self.assertEqual(first['PATH'], expected)
        self.assertEqual(session.prepare_environment(self.state, first)['PATH'], expected)
        self.assertEqual(base, original)

    def test_invalid_state_does_not_replace_existing_files(self):
        with self.assertRaises(ValueError):
            session.prepare_environment(Path('relative-state'), {})
        self.state.write_text('operator file')
        with self.assertRaises((ValueError, OSError)):
            session.prepare_environment(self.state, {})
        self.assertEqual(self.state.read_text(), 'operator file')

    def test_intermediate_managed_link_is_refused_before_profile_or_exec(self):
        env = self.environment()
        parent = self.state / 'home/.local'
        real_is_link = Path.is_symlink

        def metadata(path):
            return path == parent or real_is_link(path)

        # Windows cannot create this Unix link; the OS metadata seam still
        # exercises both consumers. The actual Linux link is checked separately.
        with patch.object(Path, 'is_symlink', metadata):
            for operation in (self.environment, lambda: self.launch(env)):
                refused = False
                try:
                    operation()
                except ValueError:
                    refused = True
                except Executed:
                    pass
                with self.subTest(operation=operation.__name__):
                    self.assertTrue(refused, 'An intermediate managed path was not validated')
        self.assertEqual(self.executions, [])

    def test_failed_template_copy_is_not_a_published_home(self):
        with patch.object(session.shutil, 'copytree', side_effect=OSError('fixture copy failure')):
            with self.assertRaises(OSError):
                self.environment()
        self.assertFalse((self.state / 'home').exists())
        self.assertFalse(any(path.name.startswith('.home-') for path in self.state.iterdir()))
        self.environment()
        self.assertEqual((self.state / 'home/.bashrc').read_text(), 'shipped defaults')

    def test_launch_applies_profile_before_exec_and_uses_source_saved_overlay(self):
        with self.assertRaises(Executed):
            self.launch(self.environment())
        path, args, env, initialized = self.executions[0]
        self.assertEqual(path, '/usr/bin/startxfce4')
        self.assertEqual(args, ['/usr/bin/startxfce4'])
        self.assertEqual(env['GTK_OVERLAY_SCROLLING'], '0')
        self.assertEqual(env['FIXTURE_PRESERVED'], 'retained')
        self.assertTrue(initialized)
        self.assertTrue(self.commands)

    def test_explicit_overlay_including_empty_is_preserved(self):
        for value in ('1', ''):
            env = self.environment()
            env['GTK_OVERLAY_SCROLLING'] = value
            with self.subTest(value=value), self.assertRaises(Executed):
                self.launch(env)
            self.assertEqual(self.executions[-1][2]['GTK_OVERLAY_SCROLLING'], value)

    def test_profile_failure_prevents_exec(self):
        env = self.environment()
        self.provider.side_effect = subprocess.CalledProcessError(1, ['xfconf-query'])
        with self.assertRaises(subprocess.CalledProcessError):
            self.launch(env)
        self.assertEqual(self.executions, [])
        self.assertFalse(self.marker.exists())

    def test_unprepared_or_foreign_session_cannot_write_profile_or_exec(self):
        env = self.environment()
        for key, value in (('HOME', str(self.old)), ('XDG_CONFIG_HOME', str(self.old / '.config')),
                           ('DBUS_SESSION_BUS_ADDRESS', ''), ('DISPLAY', '')):
            with self.subTest(key=key), self.assertRaises(ValueError):
                self.launch({**env, key: value})
        self.assertEqual(self.commands, [])
        self.assertEqual(self.executions, [])
        self.assertFalse(self.marker.exists())

    def test_corrupt_saved_overlay_is_preserved_and_prevents_exec(self):
        env = self.environment()
        with self.assertRaises(Executed):
            self.launch(env)
        self.executions.clear()
        preference = self.marker.parent / 'gtk-overlay-scrolling'
        preference.write_text('corrupt\n')
        with self.assertRaises(ValueError):
            self.launch(env)
        self.assertEqual(self.executions, [])
        self.assertEqual(preference.read_text(), 'corrupt\n')

    @unittest.skipUnless(os.name == 'posix', 'Linux symlink and private-mode contract')
    def test_home_symlink_and_nonprivate_state_are_refused(self):
        self.state.mkdir(mode=0o700)
        home = self.state / 'home'
        home.symlink_to(self.old, target_is_directory=True)
        with self.assertRaises(ValueError):
            self.environment()
        home.unlink()
        env = self.environment()
        local = home / '.local'
        for path in (local / 'share', local / 'state'):
            path.rmdir()
        local.rmdir()
        external = self.old / '.local'
        (external / 'share').mkdir(parents=True)
        (external / 'state').mkdir()
        old_data = external / 'operator-file'
        old_data.write_text('preserve')
        local.symlink_to(external, target_is_directory=True)
        with self.assertRaises(ValueError):
            self.environment()
        with self.assertRaises(ValueError):
            self.launch(env)
        self.assertEqual(self.executions, [])
        self.assertEqual(old_data.read_text(), 'preserve')
        local.unlink()
        self.state.chmod(0o755)
        with self.assertRaises(ValueError):
            self.environment()
        self.assertEqual((self.old / '.bashrc').read_text(), 'operator control-plane settings')


if __name__ == '__main__':
    unittest.main()
