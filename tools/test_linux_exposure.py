"""Opt-in native Supervisor/bridge/P/input pause in a NEW network namespace.

Cloud CLI is an explicit native executable seam, never the real GitHub CLI.
No XFCE/readiness-tree/fresh-container result is claimed by this subset.
"""
import argparse
import base64
import configparser
import json
import os
from pathlib import Path
import secrets
import shlex
import shutil
import socket
import subprocess
import sys
import tempfile
from threading import Thread

from test_linux_desktop import isolated_display, require, wait_for, authenticate, send, frame
from test_linux_bridge import Wire


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--parent-network', type=int, required=True)
    args = parser.parse_args()
    require(sys.platform == 'linux', 'Native exposure qualification requires Linux')
    namespace = Path('/proc/self/ns/net').stat().st_ino
    require(namespace != args.parent_network, 'Refusing to use the existing network namespace')
    for tool in ('ip', 'supervisord', 'supervisorctl', 'Xvfb', 'xauth'):
        require(shutil.which(tool) is not None, 'Missing native qualification tool: '+tool)
    subprocess.run(['ip', 'link', 'set', 'lo', 'up'], check=True, timeout=5)
    # Confirm these fixed product ports belong to this isolated test only.
    for port in (5901, 8089):
        with socket.create_server(('127.0.0.1', port)):
            pass
    from Xlib import X, XK, display
    from PIL import Image
    from websockets.sync.client import connect
    from csos_host.bridge import BridgeConfig
    from csos_host.exposure import Keeper
    from csos_host.presence import Lease
    from csos_host.provision import provision, load_role
    from csos_host.readiness_probe import check
    from csos_host.server import DesktopServer
    root = Path(__file__).resolve().parents[1]
    supervisor_version = subprocess.check_output(['supervisord', '--version'], text=True, timeout=5).strip()
    with isolated_display() as name, tempfile.TemporaryDirectory(prefix='csos-exposure-ns-') as temporary:
        base = Path(temporary); state = base / 'state'; tools = base / 'bin'; tools.mkdir(mode=0o700)
        password, pin = secrets.token_hex(16), secrets.token_hex(16)
        require(provision(state, {'CSOS_BRIDGE_USER':'fixture-native-user', 'CSOS_BRIDGE_PASSWORD':password,
            'CSOS_CXL_PIN':pin, 'CSOS_GH_TOKEN':'fixture-management', 'CSOS_GH_TOKEN_NO_EXPIRY':'1',
            'CODESPACE_NAME':'fixture-native-exposure'}), 'Fresh isolated provisioning failed')
        desktop = json.loads((state / 'desktop.json').read_text()); desktop['display'] = name
        (state / 'desktop.json').write_text(json.dumps(desktop))
        config = state / 'supervisord.conf'; logs = state / 'logs'; logs.mkdir(mode=0o700)
        # A real executable proves argv/env consumption without a cloud call.
        shim = tools / 'gh'
        shim.write_text('''#!/usr/bin/env python3
import json,os,pathlib,sys
base=pathlib.Path(os.environ['CSOS_EXPOSURE_FIXTURE_ROOT'])
expected=['codespace','ports','visibility','8089:private','-c','fixture-native-exposure']
valid=sys.argv[1:]==expected
record={'arguments_valid':valid,'token_matches_fixture':os.environ.get('GH_TOKEN')=='fixture-management',
        'host':os.environ.get('GH_HOST'),'prompt_disabled':bool(os.environ.get('GH_PROMPT_DISABLED')),
        'debug_disabled':'GH_DEBUG' not in os.environ and 'DEBUG' not in os.environ}
with (base/'cloud-calls.jsonl').open('a') as output:output.write(json.dumps(record)+'\\n')
sys.exit(1 if (base/'cloud-fail').exists() or not all((valid,record['token_matches_fixture'],record['debug_disabled'])) else 0)
''')
        shim.chmod(0o700)
        settings = configparser.ConfigParser(interpolation=None)
        settings.read_dict({
            'unix_http_server': {'file':str(state/'supervisor.sock'), 'chmod':'0600'},
            'supervisord': {'nodaemon':'true', 'user':str(os.getuid()), 'pidfile':str(state/'supervisord.pid'),
                           'logfile':str(logs/'supervisord.log'), 'childlogdir':str(logs)},
            'rpcinterface:supervisor': {'supervisor.rpcinterface_factory':'supervisor.rpcinterface:make_main_rpcinterface'},
            'supervisorctl': {'serverurl':'unix://'+str(state/'supervisor.sock')},
            'program:bridge': {'command':shlex.join([sys.executable, '-B', '-m', 'csos_host.bridge',
                                                   '--config',str(state/'bridge.json')]),
                'autostart':'false', 'autorestart':'true', 'startsecs':'1', 'stopwaitsecs':'5',
                'stopasgroup':'true', 'killasgroup':'true', 'redirect_stderr':'true',
                'stdout_logfile':str(logs/'bridge.log')}
        })
        with config.open('w') as stream: settings.write(stream)
        keeper = Keeper(state, config)
        service = DesktopServer(load_role(state, 'desktop.json'), presence_factory=lambda:Lease(state/'lease.json'))
        listener = socket.create_server(('127.0.0.1', 5901)); outcome = []
        worker = Thread(target=lambda:outcome.append(service.run(listener)))
        observation = display.Display(name); xroot = observation.screen().root
        window = xroot.create_window(0,0,640,480,0,observation.screen().root_depth,X.InputOutput,
                                     X.CopyFromParent,background_pixel=0x2050a0)
        window.map(); window.set_input_focus(X.RevertToParent,X.CurrentTime); observation.sync()
        code = observation.keysym_to_keycode(XK.string_to_keysym('Shift_L'))
        def held():
            observation.sync()
            return bool(observation.query_keymap()[code//8] & (1<<(code%8)))
        selected = ('PATH','GH_HOST','GH_DEBUG','DEBUG','CSOS_EXPOSURE_FIXTURE_ROOT')
        previous = {key:os.environ.get(key) for key in selected}
        os.environ.update(PATH=str(tools)+os.pathsep+os.environ.get('PATH',''), GH_HOST='unrelated.example',
                          GH_DEBUG='api', DEBUG='1', CSOS_EXPOSURE_FIXTURE_ROOT=str(base))
        environment = dict(os.environ, PYTHONPATH=str(root/'host'), PYTHONDONTWRITEBYTECODE='1')
        peer = supervisor = None
        exit_codes = []
        worker.start()
        with (logs/'supervisor-console.log').open('w') as log:
            try:
                supervisor = subprocess.Popen(['supervisord','-n','-c',str(config)], env=environment,
                                               stdout=log, stderr=log)
                def available():
                    require(supervisor.poll() is None, 'Owned Supervisor exited before its socket was ready')
                    try:
                        result = keeper._supervisor('pid')
                        return result.returncode == 0 and result.stdout.strip() == str(supervisor.pid)
                    except (OSError, subprocess.SubprocessError):
                        return False
                wait_for(available, 'Private Supervisor did not acquire its own control socket')
                for cloud_fails in (False, True):
                    if cloud_fails: (base/'cloud-fail').touch()
                    keeper.set_enabled(True)
                    require(keeper._supervisor('start','bridge').returncode == 0, 'Actual bridge did not start')
                    facts = check('ws://127.0.0.1:8089/', BridgeConfig('fixture-native-user',password), pin)
                    require(facts['jpeg_tiles'] > 0 and not (state/'lease.json').exists(), 'Preflight synthesized presence')
                    authorization = 'Basic '+base64.b64encode(('fixture-native-user:'+password).encode()).decode()
                    peer = Wire(connect('ws://127.0.0.1:8089/', additional_headers={'Authorization':authorization},
                        subprotocols=['binary'], compression=None, proxy=None, max_size=4096, close_timeout=1))
                    context = authenticate(peer,pin); frame(peer,context,Image.new('RGB',(320,240)))
                    send(peer,context,'P'); send(peer,context,'K',b'\1shift')
                    wait_for(held,'Actual client did not acquire private-display Shift')
                    wait_for((state/'lease.json').is_file,'Actual client P did not publish presence')
                    result = keeper.set_enabled(False)
                    require(result['backend_closed'] is True,'Native Supervisor/loopback did not confirm bridge stop')
                    query = ('import json,sys; from supervisor.xmlrpc import SupervisorTransport; '
                             'from xmlrpc.client import ServerProxy; '
                             'peer=ServerProxy("http://127.0.0.1",transport=SupervisorTransport(None,None,sys.argv[1])); '
                             'value=peer.supervisor.getProcessInfo("bridge"); '
                             'print(json.dumps({key:value[key] for key in ("statename","exitstatus")})); peer("close")()')
                    info = json.loads(subprocess.check_output(['/usr/bin/python3','-c',query,
                        'unix://'+str(state/'supervisor.sock')], text=True, timeout=5))
                    require(info == {'statename':'STOPPED','exitstatus':0},'Foreground bridge did not exit cleanly')
                    exit_codes.append(info['exitstatus'])
                    require(result['private_confirmed'] is not cloud_fails,'Native cloud CLI failure was not represented')
                    require(not keeper.read_control()['enabled'],'Pause was not preserved')
                    wait_for(lambda:not held(),'Supervisor bridge stop retained held input')
                    wait_for(lambda:not (state/'lease.json').exists(),'Supervisor bridge stop retained presence')
                    peer.close(); peer = None
                calls = [json.loads(line) for line in (base/'cloud-calls.jsonl').read_text().splitlines()]
                require(len(calls)==2 and all(call=={'arguments_valid':True,'token_matches_fixture':True,
                    'host':'github.com','prompt_disabled':True,'debug_disabled':True} for call in calls),
                    'Native cloud command role/target/diagnostic environment differs')
            finally:
                if peer is not None: peer.close()
                service.request_close(); worker.join(5)
                if supervisor is not None:
                    if supervisor.poll() is None:
                        keeper._supervisor('shutdown')
                    try: supervisor.wait(timeout=10)
                    except subprocess.TimeoutExpired:
                        supervisor.terminate()
                        try: supervisor.wait(timeout=5)
                        except subprocess.TimeoutExpired: supervisor.kill(); supervisor.wait(timeout=5)
                window.destroy(); observation.sync(); observation.close()
                for key,value in previous.items():
                    if value is None: os.environ.pop(key,None)
                    else: os.environ[key]=value
                require(not worker.is_alive() and service.cleanup_complete,'Owned desktop cleanup incomplete')
                if supervisor is not None: require(supervisor.returncode==0,'Private Supervisor did not exit cleanly')
        require(outcome==[True],'Actual private desktop failed')
    print(json.dumps({'native_supervisor_version':supervisor_version,'new_network_namespace':True,
        'bridge_exit_codes':exit_codes,
        'actual_bridge_pause':True,'actual_frame_input_presence':True,'cloud_cli_executable_seam':True,
        'cloud_failure_local_close':True,'held_release':True,'persistent_pause':True,'owned_cleanup':True,
        'actual_full_keeper_tree':False,'live_cloud_calls':False,'live_activity_rpc_sent':False}))


if __name__ == '__main__':
    main()
