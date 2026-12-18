import contextlib
import hashlib
import importlib.util
import io
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tools'))
import monitor


class MonitorTests(unittest.TestCase):
    def setUp(self):
        scratch = ROOT / '.local/tests'; scratch.mkdir(parents=True, exist_ok=True)
        temporary = tempfile.TemporaryDirectory(dir=scratch)
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        self.build = self.root / 'build'; self.build.mkdir()
        self.sdk = self.root / 'sdk'; (self.sdk / 'tools').mkdir(parents=True)
        (self.sdk / 'tools/idf_tools.py').write_text("print('PATH=%PATH%')\n")
        self.compiler = self.root / 'toolchain/xtensa-esp32s3-elf-gcc.exe'
        self.compiler.parent.mkdir(); self.compiler.write_bytes(b'compiler')
        self.elf = self.build / 'sample.elf'; self.elf.write_bytes(b'\x7fELFsample identified firmware')
        self.binary = self.build / 'sample.bin'; self.binary.write_bytes(b'identified application image')
        self.description = {'target':'esp32s3', 'app_elf':'sample.elf', 'app_bin':'sample.bin',
            'project_name':'sample', 'idf_path':str(self.sdk), 'c_compiler':str(self.compiler),
            'monitor_toolprefix':'xtensa-esp32s3-elf-', 'private_role':'must not be copied'}
        self.save_description()
        version = patch('monitor.metadata.version', return_value='1.11.0')
        version.start(); self.addCleanup(version.stop)

    def save_description(self):
        (self.build / 'project_description.json').write_text(json.dumps(self.description))

    def test_native_command_has_explicit_port_matching_elf_and_no_startup_reset(self):
        plan = monitor.capture_plan(self.build, 'COM7')
        command = plan['command']
        self.assertEqual(command[:3], [sys.executable, '-m', 'esp_idf_monitor'])
        self.assertEqual(command[command.index('--port')+1], 'COM7')
        self.assertEqual(command[-1], str(self.elf.resolve()))
        self.assertTrue(all(arg in command for arg in ('--no-reset','--timestamps','--save-log','--disable-auto-color')))
        self.assertEqual(command[command.index('--target')+1], 'esp32s3')
        self.assertEqual(command[command.index('--toolchain-prefix')+1],
                         str(self.compiler.parent / 'xtensa-esp32s3-elf-'))
        self.assertEqual(plan['elf_sha256'], hashlib.sha256(self.elf.read_bytes()).hexdigest())
        self.assertEqual(plan['bin_sha256'], hashlib.sha256(self.binary.read_bytes()).hexdigest())
        self.assertNotIn('private_role', json.dumps(plan))

    def test_wrong_target_path_escape_and_missing_artifact_fail_before_launch(self):
        for key, value in [('target','esp32'), ('app_elf','../outside.elf'),
                           ('app_bin',str(self.root / 'outside.bin')),
                           ('app_elf','missing.elf'), ('monitor_toolprefix','unexpected-')]:
            with self.subTest(key=key, value=value):
                original = self.description[key]; self.description[key] = value; self.save_description()
                with self.assertRaises((ValueError, OSError)): monitor.capture_plan(self.build, 'COM7')
                self.description[key] = original
        self.save_description()

    def test_missing_sdk_or_compiler_and_non_elf_fail(self):
        for path in (self.compiler, self.sdk / 'tools/idf_tools.py'):
            previous = path.read_bytes(); path.unlink()
            with self.assertRaises((ValueError, OSError)): monitor.capture_plan(self.build, 'COM7')
            path.write_bytes(previous)
        self.elf.write_bytes(b'not an ELF')
        with self.assertRaises(ValueError): monitor.capture_plan(self.build, 'COM7')

    def test_port_is_explicit_not_a_url_option_or_control_string(self):
        for port in ('', '--port', 'COM7\nreset', 'socket://example:123', 'COM7 extra'):
            with self.subTest(port=port):
                with self.assertRaises(ValueError): monitor.capture_plan(self.build, port)

    def test_missing_monitor_dependency_fails(self):
        with patch('monitor.metadata.version', side_effect=monitor.metadata.PackageNotFoundError):
            with self.assertRaises(ValueError): monitor.capture_plan(self.build, 'COM7')

    def test_dry_run_does_not_create_directory_run_subprocess_or_open_port(self):
        output = self.root / 'capture'; printed = io.StringIO()
        with patch('monitor.subprocess.call') as launch, patch('monitor.sdk_environment') as environment:
            with contextlib.redirect_stdout(printed):
                self.assertEqual(monitor.main(['--build',str(self.build),'--port','COM7',
                                               '--output',str(output),'--dry-run']),0)
        launch.assert_not_called(); environment.assert_not_called()
        self.assertFalse(output.exists())
        self.assertEqual(json.loads(printed.getvalue())['command'][-1], str(self.elf.resolve()))

    def test_fresh_capture_records_identity_uses_native_monitor_and_propagates_exit(self):
        output = self.root / 'capture'
        with patch('monitor.sdk_environment', return_value={'SDK_TEST':'yes'}), \
             patch('monitor.subprocess.call', return_value=7) as launch, contextlib.redirect_stdout(io.StringIO()):
            self.assertEqual(monitor.main(['--build',str(self.build),'--port','COM7','--output',str(output)]),7)
        arguments, options = launch.call_args
        self.assertIn('--no-reset', arguments[0])
        self.assertEqual(options['cwd'], output.resolve())
        self.assertEqual(options['env'], {'SDK_TEST':'yes'})
        self.assertNotIn('shell', options)
        receipt = json.loads((output / 'capture.json').read_text())
        self.assertEqual(receipt['elf_sha256'],hashlib.sha256(self.elf.read_bytes()).hexdigest())
        self.assertEqual(json.loads((output / 'result.json').read_text())['exit_code'],7)

    def test_existing_capture_is_never_overwritten_and_bad_config_never_launches(self):
        output = self.root / 'capture'; output.mkdir(); marker = output / 'keep'; marker.write_text('keep')
        with patch('monitor.subprocess.call') as launch, patch('monitor.sdk_environment', return_value={}):
            with contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
                monitor.main(['--build',str(self.build),'--port','COM7','--output',str(output)])
            self.assertEqual(marker.read_text(),'keep'); launch.assert_not_called()
            self.elf.unlink()
            with contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
                monitor.main(['--build',str(self.build),'--port','COM7','--output',str(self.root/'new')])
            launch.assert_not_called()
            self.assertFalse((self.root/'new').exists())

    def test_sdk_exports_are_parsed_not_evaluated_and_old_python_env_is_cleared(self):
        exports = 'IDF_PATH=' + str(self.sdk) + '\nPATH=tool;%PATH%\nESP_ROM_ELF_DIR=rom\n'
        with patch.dict(os.environ, {'PATH':'original','IDF_PYTHON_ENV_PATH':'old'}), \
             patch('monitor.subprocess.check_output', return_value=exports) as export:
            result = monitor.sdk_environment(self.sdk)
        self.assertNotIn('IDF_PYTHON_ENV_PATH', export.call_args.kwargs['env'])
        self.assertEqual(result['PATH'],'tool;original')
        self.assertEqual(result['ESP_ROM_ELF_DIR'],'rom')
        self.assertIn('--format',export.call_args.args[0])
        with patch('monitor.subprocess.check_output', return_value='not an export'):
            with self.assertRaises(ValueError): monitor.sdk_environment(self.sdk)


if __name__ == '__main__':
    unittest.main()
