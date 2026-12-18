"""Opt-in actual complete native process tree in a NEW network namespace.

Uses real XFCE/D-Bus/profile/new desktop/bridge/keeper/presence. A native gh
executable seam owns cloud replies; the namespace cannot contact Codespaces RPC.
Runtime installation must be performed before entering the network namespace.
"""
import argparse
import base64
import hashlib
import json
import os
from pathlib import Path
import secrets
import shutil
import socket
import subprocess
import sys

from test_linux_desktop import require, wait_for, authenticate, send, frame
from test_linux_bridge import Wire
from test_linux_audio import isolated_pulse


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--parent-network',type=int,required=True)
    parser.add_argument('--parent-mount',type=int,required=True)
    parser.add_argument('--state',type=Path,required=True)
    parser.add_argument('--installation',type=Path,required=True)
    parser.add_argument('--runtime',type=Path,required=True)
    parser.add_argument('--output',type=Path,required=True)
    parser.add_argument('--preserved',action='store_true')
    parser.add_argument('--abort-after-frame',action='store_true')
    parser.add_argument('--owner',help='Explicit qualification descendant marker')
    args = parser.parse_args()
    if args.owner is not None:
        require(len(args.owner)==32 and all(char in '0123456789abcdef' for char in args.owner),
                'Invalid qualification ownership marker')
    if args.abort_after_frame:
        require(os.getpid()==1,'Intentional lifetime abort requires an owned namespace init')
    require(Path('/proc/self/ns/net').stat().st_ino != args.parent_network,'Refusing existing network namespace')
    require(Path('/proc/self/ns/mnt').stat().st_ino != args.parent_mount,'Refusing existing mount namespace')
    subprocess.run(['ip','link','set','lo','up'],check=True,timeout=5)
    require(all(path.is_absolute() for path in (args.state,args.output,args.installation,args.runtime)),
            'Absolute isolated data/installation/runtime/output required')
    state, installation, run_state, output = args.state,args.installation,args.runtime,args.output
    output.mkdir(mode=0o700,parents=True,exist_ok=True)
    require(run_state.parent.parent==Path('/dev/shm') and run_state.parent.name.startswith('csos-composition-'),
            'Refusing a runtime mount outside the owned qualification fixture')
    subprocess.run(['mount','-t','tmpfs','-o','rw,nosuid,nodev,noexec,size=1m,mode=700',
                    'tmpfs',str(run_state)],check=True,timeout=5)
    from Xlib import display
    from PIL import Image
    from websockets.sync.client import connect
    from csos_host import runtime_install
    from csos_host.provision import provision, load_state
    from csos_host.supervision import start
    from csos_host.exposure import Keeper
    root = Path(__file__).resolve().parents[1]
    runtime_install.check(root,installation)
    for port in (5901,8089,16634):
        with socket.create_server(('127.0.0.1',port)):
            pass
    if args.preserved:
        saved=load_state(state)
        require(saved.bridge.username=='fixture-full-user' and saved.github_token=='fixture-management'
                and saved.exposure['codespace_name']=='fixture-full-composition','Refusing nonqualification saved roles')
        password,pin=saved.bridge.password,saved.desktop.desktop_pin
    else:
        password,pin=secrets.token_hex(16),secrets.token_hex(16)
        require(provision(state,{'CSOS_BRIDGE_USER':'fixture-full-user','CSOS_BRIDGE_PASSWORD':password,
            'CSOS_CXL_PIN':pin,'CSOS_GH_TOKEN':'fixture-management','CSOS_GH_TOKEN_NO_EXPIRY':'1',
            'CODESPACE_NAME':'fixture-full-composition'}),'Fresh isolated roles were not configured')
    desktop=json.loads((state/'desktop.json').read_text())
    if not args.preserved:
        number=next(value for value in range(170,220) if not Path(f'/tmp/.X{value}-lock').exists()
                    and not Path(f'/tmp/.X11-unix/X{value}').exists())
        desktop['display']=':'+str(number)
        (state/'desktop.json').write_text(json.dumps(desktop))
    tools=state/'fixture-bin';tools.mkdir(mode=0o700,exist_ok=True)
    shim=tools/'gh'
    shim.write_text('''#!/usr/bin/env python3
import json,os,pathlib,sys
base=pathlib.Path(os.environ['CSOS_COMPOSITION_FIXTURE'])
assert os.environ.get('GH_HOST')=='github.com'
assert os.environ.get('GH_TOKEN')=='fixture-management'
assert 'GH_DEBUG' not in os.environ and 'DEBUG' not in os.environ
args=sys.argv[1:]
visibility=base/'cloud-visibility'
if args==['codespace','ports','-c','fixture-full-composition','--json','sourcePort,visibility']:
 print(json.dumps([{'sourcePort':8089,'visibility':visibility.read_text() if visibility.exists() else 'private'}]))
elif len(args)==6 and args[:3]==['codespace','ports','visibility'] and args[4:]==['-c','fixture-full-composition'] and args[3] in ('8089:public','8089:private'):
 visibility.write_text(args[3].split(':')[1])
 with (base/'cloud-operations').open('a') as log:log.write(args[3]+'\\n')
else:sys.exit(1)
''')
    shim.chmod(0o700)
    run_directory=state/'fixture-runtime';run_directory.mkdir(mode=0o700,exist_ok=True)
    base=dict(os.environ,PATH=str(tools)+os.pathsep+os.environ.get('PATH',''),
              XDG_RUNTIME_DIR=str(run_directory),CSOS_COMPOSITION_FIXTURE=str(state),
              CSOS_NATIVE_OWNER=args.owner or secrets.token_hex(16))
    base.pop('DBUS_SESSION_BUS_ADDRESS',None);base.pop('SESSION_MANAGER',None)
    prior={key:os.environ.get(key) for key in ('PATH','CSOS_COMPOSITION_FIXTURE','XAUTHORITY')}
    os.environ.update(PATH=base['PATH'],CSOS_COMPOSITION_FIXTURE=str(state))
    keeper=Keeper(state,run_state/'supervisord.conf'); peer=None; observation=None; identities=[]
    observed_control_used_max=0
    def control(*command):
        return subprocess.run(['/usr/bin/supervisorctl','-c',str(run_state/'supervisord.conf'),*command],
                              capture_output=True,text=True,timeout=20)
    def status(phase):
        try:
            value=json.loads((run_state/'exposure-status.json').read_text())
            return value if value['phase']==phase else None
        except (OSError,ValueError,KeyError):
            return None
    def until_phase(phase):
        wait_for(lambda:status(phase), 'Complete native tree did not reach '+phase, timeout=70)
        return status(phase)
    def owned_processes():
        marker=('CSOS_NATIVE_OWNER='+base['CSOS_NATIVE_OWNER']).encode()
        found=[]
        for directory in Path('/proc').iterdir():
            if not directory.name.isdigit():continue
            try:
                if marker in (directory/'environ').read_bytes().split(b'\0'):
                    facts=(directory/'stat').read_text().rsplit(')',1)[1].split()
                    found.append({'pid':int(directory.name),'name':(directory/'comm').read_text().strip(),
                                  'state':facts[0],'ppid':int(facts[1]),'pgrp':int(facts[2]),'session':int(facts[3])})
            except OSError:pass
        return found
    def query(*args):
        env=dict(base,DISPLAY=desktop['display'],XAUTHORITY=str(run_state/'Xauthority'),
                 HOME=str(state/'home'),XDG_CONFIG_HOME=str(state/'home/.config'))
        # Connect through the native scope's own private listener. The scope
        # PID must match Supervisor; no inherited/old session bus is accepted.
        processes=control('status','xfce').stdout.split()
        require(processes[:2]==['xfce','RUNNING'],'Native XFCE was not running')
        pid=int(processes[3].rstrip(','))
        scope=json.loads((run_state/'desktop-scope.json').read_text())
        directory=Path(scope['directory'])
        require(scope['version']==1 and scope['owner']==pid and directory.parent==run_state
                and directory.name.startswith('.desktop-scope-'),'Actual private session owner differs')
        env['DBUS_SESSION_BUS_ADDRESS']='unix:path='+str(directory/'bus')
        return subprocess.check_output(['xfconf-query',*args],env=env,text=True,timeout=5).strip()
    def native_display_exclusivity():
        address='\0/tmp/.X11-unix/X'+desktop['display'][1:]
        challenger=socket.socket(socket.AF_UNIX)
        try:
            try:challenger.bind(address)
            except OSError as error:
                import errno
                require(error.errno==errno.EADDRINUSE,'Unexpected native abstract display binding failure')
            else:raise AssertionError('The desktop did not own an exclusive abstract listener')
        finally:challenger.close()
        # A second native server must fail on the live address. It must not
        # remove/replace the existing display while file locking is disabled.
        with (output/'duplicate-xserver.log').open('a') as log:
            duplicate=subprocess.Popen(['/usr/bin/Xvfb',desktop['display'],'-screen','0','640x480x24',
                '+extension','XTEST','-nolisten','tcp','-nolock','-nolisten','unix','-listen','local',
                '-auth',str(run_state/'Xauthority')],stdout=log,stderr=log)
            try:
                code=duplicate.wait(timeout=5)
                require(code!=0,'Duplicate native Xserver replaced the live desktop')
            finally:
                if duplicate.poll() is None:
                    duplicate.terminate();duplicate.wait(timeout=5)
        require(not Path('/tmp/.X'+desktop['display'][1:]+'-lock').exists(),
                'Native display created a persistent PID lock')
        require(not Path('/tmp/.X11-unix/X'+desktop['display'][1:]).exists(),
                'Native display created a filesystem socket')
    with isolated_pulse(devices=False):
        # The native source setup consumes this owned server. It cannot reach
        # the previous environment's daemon/configuration/defaults.
        for key in ('PULSE_SERVER','PULSE_RUNTIME_PATH','PULSE_STATE_PATH','PULSE_COOKIE'):
            base[key]=os.environ[key]
        try:
            for cycle in range(2):
                launch=subprocess.run([sys.executable,'-B','-m','csos_host.bootstrap','start',
                    '--source',str(root),'--state',str(state),'--installation',str(installation),
                    '--runtime',str(run_state)],env=base,
                    capture_output=True,text=True,check=True,timeout=40)
                result=json.loads(launch.stdout);identities.append(result['pid'])
                require(result['started'],'Native start did not acquire a new instance')
                wait_for(lambda:'@/tmp/.X11-unix/X'+desktop['display'][1:] in Path('/proc/net/unix').read_text(),
                         'Native abstract display listener did not appear')
                if cycle==0 and args.preserved and saved.exposure['enabled']:
                    until_phase('ready')  # Observe retained intent before the explicit test pause.
                    keeper.set_enabled(False)
                until_phase('paused')
                native_display_exclusivity()
                require(control('status','bridge').stdout.split()[:2]==['bridge','STOPPED'],
                        'Fresh paused policy started the bridge')
                old_auth=(run_state/'Xauthority').read_bytes()
                require(start(root,state,base,installation=installation,run_state=run_state)['started'] is False,
                        'Reentry started a second native tree')
                require((run_state/'Xauthority').read_bytes()==old_auth,'Reentry rewrote live Xauthority')
                (state/'home/Desktop').mkdir(exist_ok=True)
                document=state/'home/Desktop/operator-document.txt'
                if cycle==0 and not args.preserved:
                    document.write_text('persistent operator desktop document')
                    require(query('-c','xsettings','-p','/Xft/DPI')=='120','Source profile not observed')
                    query('-c','xsettings','-p','/Xft/DPI','-s','144')
                else:
                    require(document.read_text()=='persistent operator desktop document','Native restart lost desktop data')
                    require(query('-c','xsettings','-p','/Xft/DPI')=='144','Native restart overwrote operator preference')
                keeper.set_enabled(True)
                ready=until_phase('ready')
                capacity=shutil.disk_usage(run_state)
                require(capacity.total==1024*1024,'Native runtime storage is not the declared bounded tmpfs')
                observed_control_used_max=max(observed_control_used_max,capacity.used)
                require(ready['frame_checks']>=1,'Keeper claimed ready without the production frame preflight')
                authorization='Basic '+base64.b64encode(('fixture-full-user:'+password).encode()).decode()
                peer=Wire(connect('ws://127.0.0.1:8089/',additional_headers={'Authorization':authorization},
                    subprotocols=['binary'],compression=None,proxy=None,max_size=4096,close_timeout=1))
                context=authenticate(peer,pin)
                canvas=Image.new('RGB',(320,240));number,parts=frame(peer,context,canvas)
                require(number==1 and parts['jpeg']>0,'Complete native desktop did not deliver an actual image')
                canvas.save(output/('desktop-panel-'+str(cycle)+'.png'))
                send(peer,context,'P')
                wait_for((run_state/'presence-lease.json').is_file,'Complete native desktop P did not publish presence')
                os.environ['XAUTHORITY']=str(run_state/'Xauthority')
                observation=display.Display(desktop['display'])
                root_window=observation.screen().root
                atom=observation.intern_atom('_NET_SUPPORTING_WM_CHECK')
                require(root_window.get_full_property(atom,0) is not None,'No actual XFCE window manager was observed')
                screenshot=root_window.get_image(0,0,640,480,2,0xffffffff)
                Image.frombytes('RGB',(640,480),screenshot.data,'raw','BGRX').save(output/('desktop-full-'+str(cycle)+'.png'))
                if args.abort_after_frame:
                    require(all((run_state/name).is_file() for name in
                            ('supervisord.pid','desktop-scope.json','presence-lease.json')),
                            'Abort witness is missing actual live lifetime records')
                    witness={'actual_frame':True,'actual_authenticated_presence':True,
                        'actual_window_manager':True,'live_native_records':True,
                        'owned_process_count':len(owned_processes()),
                        'role_hashes':{name:hashlib.sha256((state/name).read_bytes()).hexdigest()
                            for name in ('bridge.json','desktop.json','github.json','exposure.json')},
                        'operator_document_sha256':hashlib.sha256(document.read_bytes()).hexdigest()}
                    require(witness['owned_process_count']>=6,'Abort did not own a live native tree')
                    shutil.copytree(state/'logs',output/'native-logs',dirs_exist_ok=True)
                    with (output/'abort-witness.json').open('w') as stream:
                        json.dump(witness,stream);stream.write('\n');stream.flush();os.fsync(stream.fileno())
                    print(json.dumps({'intentional_namespace_abort':True,'expected_exit':86}),flush=True)
                    os._exit(86)  # Test fault only: skip cleanup; kernel ends this PID namespace.
                keeper.set_enabled(False);until_phase('paused')
                wait_for(lambda:not (run_state/'presence-lease.json').exists(),'Pause retained actual desktop presence')
                peer.close();peer=None;observation.close();observation=None
                require(control('shutdown').returncode==0,'Complete Supervisor shutdown was refused')
                wait_for(lambda:not (run_state/'supervisord.pid').exists() and not (run_state/'supervisor.sock').exists(),
                         'Complete native Supervisor did not finish shutdown',timeout=40)
                try:
                    wait_for(lambda:not owned_processes(),'Complete native tree retained owned child processes',timeout=10)
                except AssertionError:
                    (output/('remaining-processes-'+str(cycle)+'.json')).write_text(json.dumps(owned_processes(),indent=2)+'\n')
                    raise
                log=(state/'logs/supervisord.log').read_text()
                require('stopped: port-keeper (exit status 0)' in log,
                        'Keeper did not exit cleanly during normal parent shutdown')
            require(identities[0]!=identities[1],'Native restart reused the prior process identity')
        finally:
            if peer is not None:peer.close()
            if observation is not None:observation.close()
            if (run_state/'supervisor.sock').exists():
                control('shutdown')
                wait_for(lambda:not (run_state/'supervisor.sock').exists(),'Owned Supervisor cleanup incomplete',timeout=45)
            shutil.copytree(state/'logs',output/'native-logs',dirs_exist_ok=True)
            for key,value in prior.items():
                if value is None:os.environ.pop(key,None)
                else:os.environ[key]=value
    print(json.dumps({'actual_xfce':True,'actual_private_bus':True,'persistent_home':True,
        'source_profile':True,'operator_preference_restart':True,'real_keeper_preflight':True,
        'actual_frame':True,'actual_p_only_presence':True,'native_pause':True,'native_restart':True,
        'parent_shutdown':True,'native_reentry':True,'owned_cleanup':True,'bootstrap_start':True,'container_rebuild':False,
        'separate_storage':True,'actual_runtime_tmpfs_bytes':capacity.total,
        'preserved_namespace_data':args.preserved,
        'abstract_xserver_exclusivity':True,'filesystem_display_lock':False,
        'observed_control_used_max_bytes':observed_control_used_max,
        'cloud_executable_seam':True,'live_cloud_calls':False,'real_codespaces_rpc_contacted':False}))


if __name__=='__main__':main()
