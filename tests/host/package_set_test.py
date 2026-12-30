"""Validated package output is consumed before privileged installation."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

from csos_host.package_set import read_packages


class PackageSetTests(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.addCleanup(self.temporary.cleanup)
        self.path = Path(self.temporary.name) / 'packages.json'
        self.definition = {'version': 1, 'system': ['core-one', 'libbase2'],
                           'applications': ['editor', 'viewer']}
        self.write(self.definition)

    def write(self, data):
        self.path.write_text(json.dumps(data), encoding='utf-8')

    def cli(self, group='all'):
        script = Path(__file__).parents[2] / 'host/csos_host/package_set.py'
        return subprocess.run([sys.executable, '-B', str(script), '--manifest', str(self.path),
                               '--group', group], capture_output=True, text=True)

    def test_selects_complete_ordered_groups_for_the_actual_consumer(self):
        self.assertEqual(read_packages(self.path), ('core-one', 'libbase2', 'editor', 'viewer'))
        self.assertEqual(read_packages(self.path, 'system'), ('core-one', 'libbase2'))
        self.assertEqual(read_packages(self.path, 'applications'), ('editor', 'viewer'))
        result = self.cli('applications')
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stdout, 'editor\nviewer\n')

    def test_bad_unused_group_cannot_allow_partial_privileged_install(self):
        # A system-only consumer must still reject corrupt application data.
        self.write({**self.definition, 'applications': ['editor', '--assume-yes']})
        with self.assertRaises(ValueError):
            read_packages(self.path, 'system')
        result = self.cli('system')
        self.assertEqual(result.returncode, 2)
        self.assertEqual(result.stdout, '')

    def test_unsafe_argument_tokens_never_reach_stdout(self):
        for value in ('--allow-unauthenticated', 'package name', '/tmp/package.deb',
                      'editor;command', '$(command)', 'UPPER', 'pkg\nother', '', 3, None):
            self.write({**self.definition, 'applications': ['editor', value]})
            with self.subTest(value=type(value).__name__):
                result = self.cli()
                self.assertEqual(result.returncode, 2)
                self.assertEqual(result.stdout, '')

    def test_incompatible_or_corrupt_definition_is_not_an_empty_package_set(self):
        for data in (None, [], {}, {**self.definition, 'version': True},
                     {**self.definition, 'version': 2}, {**self.definition, 'system': []},
                     {**self.definition, 'applications': 'editor'},
                     {**self.definition, 'unknown': []}):
            self.write(data)
            with self.subTest(kind=type(data).__name__), self.assertRaises(ValueError):
                read_packages(self.path)
        self.path.write_text('{', encoding='utf-8')
        self.assertEqual(self.cli().returncode, 2)
        self.path.unlink()
        self.assertEqual(self.cli().returncode, 2)

    def test_duplicate_fields_and_packages_are_rejected(self):
        for text in ('{"version":1,"system":["base"],"system":["other"],"applications":["edit"]}',
                     '{"version":1,"system":["base","base"],"applications":["edit"]}',
                     '{"version":1,"system":["base"],"applications":["base"]}'):
            self.path.write_text(text, encoding='utf-8')
            result = self.cli()
            self.assertEqual(result.returncode, 2)
            self.assertEqual(result.stdout, '')

    def test_unknown_group_does_not_fall_back_to_installing_everything(self):
        with self.assertRaises(ValueError):
            read_packages(self.path, 'unrecognized')
        self.assertEqual(self.cli('unrecognized').returncode, 2)


@unittest.skipUnless(os.name == 'posix', 'Actual Bash installer seam requires Linux')
class ApplicationInstallerTests(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.addCleanup(self.temporary.cleanup)
        self.root = Path(self.temporary.name) / 'checkout with spaces'
        source = Path(__file__).parents[2]
        for name in ('desktop/install-daily-apps.sh', 'host/csos_host/package_set.py'):
            target = self.root / name
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(source / name, target)
        self.manifest = self.root / 'host/linux-packages.json'
        self.manifest.write_text(json.dumps({'version': 1, 'system': ['base'],
                                             'applications': ['editor', 'viewer']}))
        fake = self.root / 'fake-bin'
        fake.mkdir()
        sudo = fake / 'sudo'
        sudo.write_text('#!/bin/sh\nprintf "CALL\\n" >> "$CSOS_TEST_LOG"\nprintf "%s\\n" "$@" >> "$CSOS_TEST_LOG"\n')
        sudo.chmod(0o755)
        python = fake / 'python3'
        python.write_text('#!/bin/sh\nexec "$CSOS_TEST_PYTHON" "$@"\n')
        python.chmod(0o755)
        self.log = self.root / 'apt-arguments.log'
        self.env = {**os.environ, 'PATH': str(fake) + os.pathsep + os.environ.get('PATH', ''),
                    'CSOS_TEST_LOG': str(self.log), 'CSOS_TEST_PYTHON': sys.executable}

    def run_installer(self):
        return subprocess.run(['bash', str(self.root / 'desktop/install-daily-apps.sh')],
                              env=self.env, capture_output=True, text=True, timeout=10)

    def test_explicit_installer_passes_only_the_application_group_as_separate_arguments(self):
        result = self.run_installer()
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(self.log.read_text(),
                         'CALL\napt-get\nupdate\nCALL\napt-get\ninstall\n--no-install-recommends\neditor\nviewer\n')

    def test_invalid_definition_fails_before_any_privileged_command(self):
        self.manifest.write_text('{"version":1,"system":["base"],"applications":["--option"]}')
        self.assertNotEqual(self.run_installer().returncode, 0)
        self.assertFalse(self.log.exists())


if __name__ == '__main__':
    unittest.main()
