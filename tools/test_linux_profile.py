"""Opt-in real xfconf/profile/restore on private X/DBus/home/configuration.

No existing XFCE property, user theme, Pulse daemon or service is changed.
Own the foreground xfconfd directly; never terminate a discovered global PID.
"""
import configparser
import json
import os
from pathlib import Path
import shlex
import shutil
import signal
import subprocess
import sys
import tempfile

from test_linux_desktop import isolated_display,require,wait_for


def worker(directory):
    from csos_host.desktop_profile import apply
    assets=Path(__file__).resolve().parents[1]/'desktop'
    home=directory/'home';config=directory/'config'
    service=configparser.ConfigParser(interpolation=None)
    service.read('/usr/share/dbus-1/services/org.xfce.Xfconf.service')
    command=shlex.split(service['D-BUS Service']['Exec'])
    require(len(command)==1 and Path(command[0]).is_absolute(),'Unexpected xfconfd activation command')
    version=subprocess.check_output([*command,'--version'],text=True).strip()
    daemon=None
    def owner():
        require(daemon.poll() is None,'Owned xfconfd stopped unexpectedly')
        result=subprocess.run(['dbus-send','--session','--dest=org.freedesktop.DBus','--print-reply',
            '--reply-timeout=2000','/org/freedesktop/DBus','org.freedesktop.DBus.NameHasOwner',
            'string:org.xfce.Xfconf'],capture_output=True,text=True,timeout=3,check=True)
        return 'boolean true' in result.stdout
    def start(log):
        nonlocal daemon
        daemon=subprocess.Popen(command,stdout=log,stderr=log)
        wait_for(owner,'Owned xfconfd did not acquire its private session name')
    def stop():
        nonlocal daemon
        if daemon is None:return
        daemon.terminate()
        try:require(daemon.wait(timeout=5)==0,'Owned xfconfd cleanup failed')
        except subprocess.TimeoutExpired:
            daemon.kill();daemon.wait(timeout=5);raise
        daemon=None
    def query(channel,path,*options):
        require(daemon.poll() is None,'Owned xfconfd stopped before query')
        return subprocess.check_output(['xfconf-query','-c',channel,'-p',path,*options],text=True,timeout=5).strip()
    with (directory/'xfconfd.log').open('w') as log:
        try:
            start(log)
            require(apply(assets,home,config),'Initial profile was not applied')
            require(query('xsettings','/Xft/DPI')=='120','Source DPI not applied')
            require(query('xfwm4','/general/use_compositing')=='false','Source compositing setting differs')
            require(query('xfce4-panel','/panels/panel-1/size')=='40','Source panel size differs')
            require(query('xfce4-panel','/panels/panel-1/plugin-ids').splitlines()[-11:]==
                    [str(value) for value in range(101,112)],'Source plugin array differs')
            require(query('xfce4-panel','/plugins/plugin-111/custom-title')=='Session','Existing label not translated')
            css=home/'.themes/CSOS-Greybird/gtk-3.0/gtk.css'
            gtk2=css.parents[1]/'gtk-2.0'
            require(gtk2.is_symlink() and os.readlink(gtk2)=='/usr/share/themes/Greybird/gtk-2.0','GTK2 base theme link differs')
            query('xsettings','/Xft/DPI','-s','144')
            query('xsettings','/operator-fixture','--create','-t','int','-s','7')
            css.write_text('operator CSS')
            require(not apply(assets,home,config),'Ordinary startup reapplied defaults')
            require(query('xsettings','/Xft/DPI')=='144' and css.read_text()=='operator CSS','Operator changes lost')
            require(apply(assets,home,config,restore=True),'Explicit restore was not applied')
            require(query('xsettings','/Xft/DPI')=='120','Restore did not recover source DPI')
            require(query('xsettings','/operator-fixture')=='7','Restore changed an unmanaged property')
            require('min-width: 12px' in css.read_text(),'Restore did not recover source CSS')
            # A real filesystem failure in the managed theme, with no fake
            # xfconf success. Interrupted restore must remain observable.
            theme=css.parent;saved=theme.with_name('gtk-3.0.saved')
            theme.rename(saved);theme.write_text('fixture blocked directory')
            try:
                try:apply(assets,home,config,restore=True)
                except OSError:pass
                else:raise AssertionError('Corrupt managed directory did not fail restore')
                try:apply(assets,home,config)
                except RuntimeError:pass
                else:raise AssertionError('Incomplete restore was hidden by initialized marker')
            finally:theme.unlink();saved.rename(theme)
            require(apply(assets,home,config,restore=True),'Explicit retry did not recover')
            # Actual XML backend flush/reopen, beyond a single daemon lifetime.
            query('xsettings','/Xft/DPI','-s','144');stop();start(log)
            require(query('xsettings','/Xft/DPI')=='144','Operator property did not survive daemon restart')
            require(not apply(assets,home,config),'Daemon restart reapplied defaults')
            require(query('xsettings','/operator-fixture')=='7','Unmanaged property did not persist')
        finally:stop()
    print(json.dumps({'actual_xfconf':True,'version':version,'source_profile':True,'typed_array':True,
                      'ordinary_preservation':True,'explicit_restore':True,'interrupted_restore':True,
                      'daemon_restart':True,'owned_cleanup':True,'existing_config_used':False}))


def main():
    for tool in ('dbus-run-session','dbus-send','xfconf-query'):
        require(shutil.which(tool) is not None,'Missing required Linux tool: '+tool)
    with isolated_display(),tempfile.TemporaryDirectory(prefix='csos-profile-') as name:
        directory=Path(name)
        for folder in ('home','config','data','cache','runtime'):(directory/folder).mkdir(mode=0o700)
        env=os.environ.copy()
        env.update(HOME=str(directory/'home'),XDG_CONFIG_HOME=str(directory/'config'),
                   XDG_DATA_HOME=str(directory/'data'),XDG_CACHE_HOME=str(directory/'cache'),
                   XDG_RUNTIME_DIR=str(directory/'runtime'),LC_ALL='C',PYTHONDONTWRITEBYTECODE='1')
        env.pop('XFCONF_RUN_IN_TEST_MODE',None)
        child=subprocess.Popen(['dbus-run-session','--',sys.executable,'-B',str(Path(__file__).resolve()),
                                '--worker',str(directory)],env=env,start_new_session=True)
        try:require(child.wait(timeout=90)==0,'Private profile worker failed')
        finally:
            try:os.killpg(child.pid,signal.SIGTERM)
            except ProcessLookupError:pass
            try:child.wait(timeout=5)
            except subprocess.TimeoutExpired:
                os.killpg(child.pid,signal.SIGKILL);child.wait(timeout=5);raise


if __name__=='__main__':
    if len(sys.argv)==3 and sys.argv[1]=='--worker':worker(Path(sys.argv[2]))
    else:main()
