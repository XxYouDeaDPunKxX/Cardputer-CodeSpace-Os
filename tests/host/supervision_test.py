"""Native process-tree configuration at the same interface used by startup."""
import configparser
import io
import json
import os
from pathlib import Path
import shlex
import subprocess
import tempfile
import unittest

from csos_host.server import HostConfig
from csos_host import supervision


class SupervisionTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.base = Path(temporary.name)
        self.state = self.base / 'state with spaces 25%'
        self.run_state = self.base / 'volatile with spaces 25%'
        self.release = self.state / 'releases' / ('f' * 64)
        self.desktop = HostConfig(':77', 'fixture-private-pin')

    def config(self, desktop=None):
        native = supervision.configuration(self.state, self.release, desktop or self.desktop, run_state=self.run_state)
        stream = io.StringIO(); native.write(stream)
        parsed = configparser.ConfigParser()
        parsed.read_string(stream.getvalue())
        self.assertNotIn('fixture-private-pin', stream.getvalue())
        return parsed

    def command(self, config, name):
        return shlex.split(config['program:' + name]['command'])

    def test_native_tree_executes_only_real_release_modules_and_source_display(self):
        config = self.config()
        python = str(self.release / 'venv/bin/python')
        common = [python, '-B', '-m']
        self.assertEqual(self.command(config, 'xvfb'), ['/usr/bin/Xvfb', ':77', '-screen', '0', '640x480x24',
            '+extension', 'XTEST', '-nolisten', 'tcp', '-nolock', '-nolisten', 'unix', '-listen', 'local',
            '-auth', str(self.run_state / 'Xauthority')])
        self.assertEqual(self.command(config, 'xfce'), [*common,
            'csos_host.desktop_scope', '--state', str(self.state), '--assets', str(self.release / 'desktop'),
            '--runtime', str(self.run_state)])
        self.assertEqual(self.command(config, 'desktop'), [*common, 'csos_host', '--config',
            str(self.state / 'desktop.json'), '--presence-lease', str(self.run_state / 'presence-lease.json')])
        self.assertEqual(self.command(config, 'bridge'), [*common, 'csos_host.bridge', '--config',
                                                         str(self.state / 'bridge.json')])
        self.assertEqual(self.command(config, 'port-keeper'), [*common, 'csos_host.exposure', 'run',
            '--state', str(self.state), '--supervisor-config', str(self.run_state / 'supervisord.conf')])
        self.assertEqual(self.command(config, 'csos-presence'), ['/usr/bin/env', 'node',
            str(self.release / 'host/presence_rpc.cjs'), '--lease', str(self.run_state / 'presence-lease.json'),
            '--control', str(self.state / 'exposure.json')])
        names = ('xvfb','xfce','desktop','bridge','port-keeper','csos-presence')
        self.assertEqual({name:config.getint('program:' + name,'priority') for name in names},
                         {'xvfb':10,'xfce':20,'desktop':30,'bridge':40,'port-keeper':50,'csos-presence':999})
        self.assertFalse(config.getboolean('program:bridge','autostart'))
        for name in names:
            self.assertEqual(config.getboolean('program:'+name,'stopasgroup'), name != 'xfce')
            self.assertTrue(config.getboolean('program:'+name,'killasgroup'))
        self.assertEqual(config['unix_http_server']['file'], str(self.run_state / 'supervisor.sock'))
        self.assertEqual(config['supervisord']['pidfile'], str(self.run_state / 'supervisord.pid'))
        self.assertEqual(config['supervisorctl']['serverurl'], 'unix://' + str(self.run_state / 'supervisor.sock'))
        self.assertEqual(config['supervisord']['logfile'], str(self.state / 'logs/supervisord.log'))
        self.assertFalse(self.state.exists(), 'Pure configuration wrote product state')

    def test_validated_display_controls_xvfb_without_embedding_credentials(self):
        config = self.config(HostConfig(':178','other-fixture-pin'))
        self.assertEqual(self.command(config, 'xvfb')[1], ':178')

    def test_native_425_logfile_consumption_preserves_literal_percent_paths(self):
        native=supervision.configuration(self.state,self.release,self.desktop,run_state=self.run_state)
        stream=io.StringIO();native.write(stream)
        raw=configparser.ConfigParser(interpolation=None);raw.read_string(stream.getvalue())
        # Tagged4.2.5 saneget expands every field, then process logfile parsing
        # explicitly expands stdout/stderr a second time. This characterized
        # boundary was observed failing in the real native ServerOptions parser.
        self.assertEqual(raw['program:xvfb']['stdout_logfile'] % {} % {},str(self.state/'logs/xvfb.log'))
        self.assertEqual(raw['program:xfce']['stdout_logfile'] % {} % {},str(self.state/'logs/xfce.log'))

    @unittest.skipUnless(os.name=='posix','Actual distro Supervisor configuration parser')
    def test_actual_native_parser_accepts_spaced_percent_state_and_all_real_programs(self):
        (self.state/'logs').mkdir(mode=0o700,parents=True)
        self.run_state.mkdir(mode=0o700)
        path=self.run_state/'supervisord.conf'
        with path.open('w') as stream:
            supervision.configuration(self.state,self.release,self.desktop,run_state=self.run_state).write(stream)
        script=('import json,sys;from supervisor.options import ServerOptions;'
                'o=ServerOptions();o.realize(["-c",sys.argv[1]],doc="CS OS isolated parser check");'
                'print(json.dumps({p.name:p.stdout_logfile for g in o.process_group_configs for p in g.process_configs}))')
        result=json.loads(subprocess.check_output(['/usr/bin/python3','-c',script,str(path)],text=True,timeout=10))
        self.assertEqual(set(result),{'xvfb','xfce','desktop','bridge','port-keeper','csos-presence'})
        self.assertEqual(result['xvfb'],str(self.state/'logs/xvfb.log'))

    def test_invalid_or_truncated_native_paths_are_refused_before_any_output(self):
        for path in (Path('relative'), self.base/'invalid;truncated', self.base/'invalid#comment',
                     self.base/'invalid\nline'):
            for state,release,run in ((path,self.release,self.run_state),(self.state,path,self.run_state),
                                      (self.state,self.release,path)):
                with self.subTest(path=str(path)),self.assertRaises(ValueError):
                    supervision.configuration(state,release,self.desktop,run_state=run)
        with self.assertRaises(ValueError):
            supervision.configuration(self.state,self.release,{'display':':77'},run_state=self.run_state)
        for value in (':77;comment',':77#comment'):
            with self.assertRaises(ValueError):
                supervision.configuration(self.state,self.release,HostConfig(value,'fixture-pin'),run_state=self.run_state)


if __name__ == '__main__':
    unittest.main()
