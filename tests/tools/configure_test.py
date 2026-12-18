import contextlib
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


class ConfigureTests(unittest.TestCase):
    def setUp(self):
        spec = importlib.util.spec_from_file_location('configure', ROOT / 'tools/configure.py')
        self.module = importlib.util.module_from_spec(spec); spec.loader.exec_module(self.module)
        temporary = tempfile.TemporaryDirectory(); self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        self.input = self.root / 'private.json'
        self.data = {'codespace_name':'fixture-space', 'wss_host':'fixture-space-8089.app.github.dev',
                     'github_token':'fixture-secret-token', 'bridge_user':'fixture-user',
                     'bridge_password':'fixture-"quoted"\\password', 'cxl_pin':'fixture-pin'}
        self.save()

    def save(self):
        self.input.write_text(json.dumps(self.data), encoding='utf-8')

    def test_explicit_header_and_endpoint_only_defaults_without_wifi_or_printed_secrets(self):
        output = io.StringIO()
        with patch.object(self.module, 'ROOT', self.root), contextlib.redirect_stdout(output):
            self.assertEqual(self.module.main(['--config', str(self.input)]), 0)
        header = self.root / 'firmware/components/csos_device/include/csos/access_preset_private.h'
        defaults = self.root / '.local/private-access/sdkconfig.defaults'
        self.assertTrue(header.is_file())
        self.assertEqual(defaults.read_text(), 'CONFIG_CSOS_PRIVATE_ACCESS_PRESET=y\n'
                         'CONFIG_CSOS_WSS_HOST="fixture-space-8089.app.github.dev"\n')
        for field in ('github_token','bridge_user','bridge_password','cxl_pin'):
            self.assertNotIn(self.data[field], output.getvalue())
            self.assertNotIn(self.data[field], defaults.read_text())
        self.assertNotIn('WIFI', defaults.read_text())

    def test_validation_precedes_all_output_and_preserves_a_previous_generation(self):
        self.module.generate(self.input, self.root)
        files = [p for p in self.root.rglob('*') if p.is_file() and p != self.input]
        before = {p:p.read_bytes() for p in files}
        original = dict(self.data)
        cases = [('github_token',''),('github_token','bad token'),('github_token','bad\nheader'),
                 ('github_token','x'*256),('github_token','\x7f'),('github_token','é'),
                 ('codespace_name','wrong/path'),('codespace_name','x'*81),
                 ('wss_host','other-8089.app.github.dev'),('wss_host','https://fixture-space-8089.app.github.dev'),
                 ('bridge_user','user:colon'),('bridge_user','x'*65),('bridge_password','x'*129),
                 ('cxl_pin','x'*65),('cxl_pin',4),('wifi_ssid','unrequested')]
        for key,value in cases:
            with self.subTest(field=key, value_type=type(value).__name__):
                self.data = {**original, key:value}; self.save()
                with self.assertRaises(ValueError): self.module.generate(self.input, self.root)
                self.assertEqual({p:p.read_bytes() for p in files}, before)
        self.input.write_text('{"github_token":"first","github_token":"second"}')
        with self.assertRaises(ValueError): self.module.generate(self.input, self.root)

    def test_cli_errors_suppress_input_values_and_traceback(self):
        self.input.write_text('{"github_token":"fixture-sensitive-malformed"', encoding='utf-8')
        result = subprocess.run([sys.executable,'-B',str(ROOT/'tools/configure.py'),'--config',str(self.input)],
                                capture_output=True,text=True)
        self.assertEqual(result.returncode, 2)
        self.assertNotIn('fixture-sensitive', result.stdout+result.stderr)
        self.assertNotIn('Traceback', result.stderr)

    def test_generated_cpp_literal_roundtrips_exact_roles(self):
        compiler = os.environ.get('CXX')
        if not compiler:self.skipTest('Run tools/test.py with its CXX compiler')
        self.data['github_token']='x'*255; self.save()
        self.module.generate(self.input, self.root)
        source = self.root/'literal.cpp'
        source.write_text('#include "csos/access_preset_private.h"\n#include <cstring>\n'
            'int main(){const auto& p=csos::PrivateAccessPreset;return '
            'std::strlen(p.githubToken)!=255 || std::strcmp(p.name,"fixture-space") || '
            'std::strcmp(p.servicePassword,"fixture-\\\"quoted\\\"\\\\password") || '
            'std::strcmp(p.desktopPin,"fixture-pin");}\n')
        executable=self.root/('literal.exe' if os.name=='nt' else 'literal')
        subprocess.run([compiler,'-std=c++17','-Wall','-Wextra','-Werror','-I',
            str(self.root/'firmware/components/csos_device/include'),'-I',
            str(ROOT/'firmware/components/csos_core/include'),str(source),'-o',str(executable)],check=True)
        environment=dict(os.environ,PATH=str(Path(compiler).parent)+os.pathsep+os.environ.get('PATH',''))
        subprocess.run([str(executable)],check=True,env=environment)


if __name__ == '__main__':unittest.main()
