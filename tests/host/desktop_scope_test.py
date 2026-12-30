"""Native XFCE logout at the process scope interface, real private files."""
import json
import os
from pathlib import Path
import subprocess
import tempfile
import unittest
from unittest.mock import patch
import xml.etree.ElementTree as ET

from csos_host import desktop_scope as scope, desktop_session


class Child:
    pid=12345
    def __init__(self):self.returncode=None
    def poll(self):return self.returncode
    def wait(self, *, timeout=None):
        if self.returncode is None:raise subprocess.TimeoutExpired(['fixture-native-xfce'],timeout)
        return self.returncode


class DesktopScopeTests(unittest.TestCase):
    def setUp(self):
        temporary=tempfile.TemporaryDirectory();self.addCleanup(temporary.cleanup)
        self.root=Path(temporary.name);self.state=self.root/'state';self.state.mkdir(mode=0o700)
        self.run_state=self.root/'runtime';self.run_state.mkdir(mode=0o700)
        self.skeleton=self.root/'skeleton';self.skeleton.mkdir()
        self.assets=Path(__file__).resolve().parents[2]/'desktop'
        self.child=Child();self.handlers={};self.native=[];self.logouts=[];self.iterations=0
        self.failure_count=0;self.ordinary_exit=None
        self.guard=self.run_state/'desktop-scope.json'
        template=patch.object(desktop_session,'_SKELETON',self.skeleton);template.start();self.addCleanup(template.stop)
        for target,options in ((scope.subprocess,{'Popen':self.spawn,'run':self.logout}),):
            for name,function in options.items():
                patched=patch.object(target,name,side_effect=function);patched.start();self.addCleanup(patched.stop)
        signals=patch.object(scope.signal,'signal',side_effect=self.register);signals.start();self.addCleanup(signals.stop)
        sleeping=patch.object(scope.time,'sleep',side_effect=self.tick);sleeping.start();self.addCleanup(sleeping.stop)

    def register(self,number,handler):
        if callable(handler):self.handlers[number]=handler
        return None

    def spawn(self,command,*,env):
        self.native.append(command)
        self.assertEqual(command[0:2],['/usr/bin/dbus-run-session','--config-file'])
        cfg=Path(command[2]);root=ET.fromstring(cfg.read_text())
        self.assertEqual(cfg.parent.parent,self.run_state)
        self.assertEqual(root.findtext('include'),'/usr/share/dbus-1/session.conf')
        address=root.findtext('listen')
        self.assertTrue(address.startswith('unix:path='))
        self.assertEqual(command[3:7],['--',scope.sys.executable,'-B','-m'])
        self.assertEqual(command[7:],['csos_host.desktop_session','--state',str(self.state),'--assets',str(self.assets)])
        self.assertEqual(env['HOME'],str(self.state/'home'))
        self.assertEqual(env['XDG_CONFIG_HOME'],str(self.state/'home/.config'))
        self.assertEqual(env['DISPLAY'],':177')
        self.assertNotIn('DBUS_SESSION_BUS_ADDRESS',env)
        self.assertTrue(self.guard.exists())
        self.address=address
        # Native listener creation is an OS seam. Its lifecycle is real in Linux.
        Path(address.removeprefix('unix:path=')).touch()
        return self.child

    def logout(self,command,*,env,**options):
        self.assertEqual(command,['dbus-send','--session','--print-reply','--reply-timeout=2000',
            '--dest=org.xfce.SessionManager','/org/xfce/SessionManager','org.xfce.Session.Manager.Logout',
            'boolean:false','boolean:true'])
        self.assertEqual(env['DBUS_SESSION_BUS_ADDRESS'],self.address)
        self.assertEqual(options['timeout'],3)
        self.logouts.append(command)
        if len(self.logouts)<=self.failure_count:
            raise subprocess.CalledProcessError(1,command)
        self.child.returncode=0
        return subprocess.CompletedProcess(command,0)

    def tick(self,delay):
        self.iterations+=1
        self.assertLess(self.iterations,10,'Scope stopped making bounded test progress')
        if self.ordinary_exit is not None:self.child.returncode=self.ordinary_exit
        else:self.handlers[scope.signal.SIGTERM](scope.signal.SIGTERM,None)

    def run_scope(self):
        return scope.run(self.state,self.assets,{'DISPLAY':':177','HOME':str(self.root/'foreign-home'),
            'DBUS_SESSION_BUS_ADDRESS':'unix:path=fixture-foreign-bus'},run_state=self.run_state)

    def test_stop_requests_native_logout_on_own_bus_then_waits_for_normal_exit(self):
        self.assertEqual(self.run_scope(),0)
        self.assertEqual(len(self.logouts),1)
        self.assertIsNotNone(self.child.returncode)
        self.assertFalse(self.guard.exists())
        self.assertFalse(any(self.run_state.glob('.desktop-scope-*')))

    def test_early_native_logout_failure_retries_without_releasing_live_scope(self):
        self.failure_count=1
        self.assertEqual(self.run_scope(),0)
        self.assertEqual(len(self.logouts),2)
        self.assertFalse(self.guard.exists())

    def test_ordinary_native_logout_releases_scope_without_forcing_another_logout(self):
        self.ordinary_exit=0
        self.assertEqual(self.run_scope(),0)
        self.assertEqual(self.logouts,[])
        self.assertFalse(self.guard.exists())

    def test_abnormal_native_exit_retains_scope_and_refuses_duplicate_start(self):
        self.ordinary_exit=1
        self.assertEqual(self.run_scope(),1)
        record=json.loads(self.guard.read_text())
        self.assertEqual(record['version'],1)
        self.assertTrue(any(self.run_state.glob('.desktop-scope-*')))
        calls=len(self.native)
        with self.assertRaises((ValueError,RuntimeError,OSError)):
            self.run_scope()
        self.assertEqual(len(self.native),calls)

    def test_unresolved_operator_record_is_not_overwritten_or_removed(self):
        self.guard.write_text('unresolved native session owner')
        with self.assertRaises((ValueError,RuntimeError,OSError)):
            self.run_scope()
        self.assertEqual(self.guard.read_text(),'unresolved native session owner')
        self.assertEqual(self.native,[])
        self.assertFalse((self.state/'home').exists())


if __name__=='__main__':unittest.main()
