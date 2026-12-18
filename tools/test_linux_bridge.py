"""Opt-in actual authenticated websockify/new-pair/X11/EOF qualification.

Temporary config/listeners/display only; no public port or previous service is
used. Runs the exact upstream bridge process and production desktop runtime.
"""
import base64
import json
from pathlib import Path
import random
import secrets
import socket
import subprocess
import sys
import tempfile
from threading import Thread
from test_linux_desktop import isolated_display,require,wait_for,authenticate,send,frame


class Wire:
    def __init__(self, websocket):
        self.websocket=websocket;self.buffer=bytearray();self.timeout=5
        self.maximum=self.total=0
    def recv(self, size):
        if not self.buffer:
            message=self.websocket.recv(timeout=self.timeout)
            require(isinstance(message,bytes),'Bridge sent a text WebSocket message')
            require(0<len(message)<=4096,'Bridge exceeded the native4096-byte message bound')
            self.maximum=max(self.maximum,len(message));self.total+=len(message);self.buffer.extend(message)
        result=bytes(self.buffer[:size]);del self.buffer[:size];return result
    def sendall(self, data):
        # Real fragmented WebSocket messages must remain one ordered TCP stream.
        if len(data)>8:self.websocket.send([data[:3],data[3:]])
        else:self.websocket.send(data)
    def settimeout(self, value):self.timeout=value
    def close(self):self.websocket.close()


def bridge_case(display_name):
    from Xlib import X,XK,display
    from PIL import Image
    from websockets.exceptions import InvalidStatus
    from websockets.sync.client import connect
    from csos_host.server import DesktopServer,HostConfig
    from csos_host.bridge import BridgeConfig
    from csos_host.presence import Lease
    from csos_host.readiness_probe import check
    observation=display.Display(display_name);window=None;peer=None
    pin=secrets.token_hex(16)
    presence_directory=tempfile.TemporaryDirectory(prefix='csos-bridge-presence-')
    lease_path=Path(presence_directory.name)/'lease.json'
    server=DesktopServer(HostConfig(display_name,pin,fps=20,stretch=False),
                         presence_factory=lambda:Lease(lease_path))
    listener=socket.create_server(('127.0.0.1',0));outcome=[]
    worker=Thread(target=lambda:outcome.append(server.run(listener)))
    worker.start()
    try:
        root=observation.screen().root
        window=root.create_window(0,0,640,480,0,observation.screen().root_depth,X.InputOutput,
                                  X.CopyFromParent,background_pixel=0x2050a0)
        window.map();window.set_input_focus(X.RevertToParent,X.CurrentTime);observation.sync()
        gc=window.create_gc();noise=random.Random(741)
        for top in range(0,480,16):window.put_image(gc,0,top,640,16,X.ZPixmap,24,0,noise.randbytes(640*16*4))
        observation.sync();gc.free()
        with tempfile.TemporaryDirectory(prefix='csos-bridge-') as directory:
            config=Path(directory)/'bridge.json'
            user,password='fixture-user',secrets.token_hex(16)
            config.write_text(json.dumps(dict(version=1,username=user,password=password)),encoding='utf-8');config.chmod(0o600)
            with socket.create_server(('127.0.0.1',0)) as reservation:port=reservation.getsockname()[1]
            script=('import multiprocessing,sys; from csos_host.bridge import load_config,create_proxy; '
                    'multiprocessing.set_start_method("fork",force=True); '
                    'create_proxy(load_config(sys.argv[1]),listen_port=int(sys.argv[2]),target_port=int(sys.argv[3])).start_server()')
            with (Path(directory)/'bridge.log').open('wb') as log:
                process=subprocess.Popen([sys.executable,'-B','-c',script,str(config),str(port),str(listener.getsockname()[1])],
                                         stdout=log,stderr=log)
                try:
                    def ready():
                        require(process.poll() is None,'Owned bridge exited during startup')
                        try:
                            with socket.create_connection(('127.0.0.1',port),timeout=.1):return True
                        except OSError:return False
                    wait_for(ready,'Owned authenticated bridge did not bind')
                    url=f'ws://127.0.0.1:{port}/'
                    def open_ws(authorization=None):
                        headers={} if authorization is None else {'Authorization':authorization}
                        return connect(url,subprotocols=['binary'],compression=None,additional_headers=headers,
                                       proxy=None,open_timeout=3,close_timeout=2,max_size=4096)
                    wrong='Basic '+base64.b64encode((user+':incorrect').encode('ascii')).decode('ascii')
                    for authorization,status in ((None,401),(wrong,401),('Bearer arbitrary',403),('Basic A',403)):
                        try:unexpected=open_ws(authorization)
                        except InvalidStatus as error:
                            require(error.response.status_code==status,'Wrong source HTTP refusal')
                            require(error.response.headers.get('Content-Length')=='0','Unframed HTTP auth refusal')
                        else:
                            unexpected.close();raise AssertionError('Invalid bridge authentication accepted')
                    correct='Basic '+base64.b64encode((user+':'+password).encode('ascii')).decode('ascii')
                    preflight=check(url,BridgeConfig(user,password),pin)
                    require(preflight['frame']==1 and preflight['jpeg_tiles']>0,
                            'Production preflight did not decode an actual complete frame')
                    require(not lease_path.exists(),'Operational preflight synthesized Cardputer presence')
                    with open_ws(correct) as probe:
                        require(probe.subprotocol=='binary','Wrong negotiated bridge subprotocol')
                        authenticate(Wire(probe),pin,0)
                    peer=Wire(open_ws(correct));context=authenticate(peer,pin)
                    number,parts=frame(peer,context,Image.new('RGB',(320,240)))
                    require(number==1 and parts['jpeg']>0 and peer.maximum==4096 and peer.total>8192,
                            'Actual noisy capture did not exercise the native message boundary')
                    send(peer,context,'K',b'\1shift')
                    code=observation.keysym_to_keycode(XK.string_to_keysym('Shift_L'))
                    def held():
                        observation.sync();return bool(observation.query_keymap()[code//8] & (1<<(code%8)))
                    wait_for(held,'Paired input did not cross the authenticated WebSocket bridge')
                    peer.close();peer=None
                    wait_for(lambda:not held(),'WebSocket EOF did not release actual held Shift')
                    with open_ws(correct) as reconnect:
                        wire=Wire(reconnect);newer=authenticate(wire,pin)
                        require(newer.session!=context.session,'WebSocket reconnect reused old desktop identity')
                        number,parts=frame(wire,newer,Image.new('RGB',(320,240)))
                        require(number==1 and parts['jpeg']>0,'Reconnected bridge missed a fresh actual frame')
                        send(wire,newer,'K',b'\1shift')
                        wait_for(held,'Reconnected client did not acquire actual Shift')
                        process.terminate();process.wait(timeout=5)
                        require(process.returncode==0,'Bridge stop failed with an active client')
                        wait_for(lambda:not held(),'Bridge process stop retained a child TCP session or held Shift')
                    print(json.dumps(dict(actual_bridge=True,binary=True,message_bound=4096,
                                          framed_refusals=True,fragmented_client=True,held_release=True,reconnect=True,
                                          active_client_stop=True,production_preflight=True,
                                          preflight_renews_presence=False)))
                finally:
                    if peer is not None:peer.close();peer=None
                    if process.poll() is None:process.terminate()
                    try:process.wait(timeout=5)
                    except subprocess.TimeoutExpired:process.kill();process.wait(timeout=5)
                    require(process.returncode==0,'Owned bridge did not terminate cleanly')
    finally:
        if peer is not None:peer.close()
        server.request_close();worker.join(5)
        if window is not None:window.destroy();observation.sync()
        observation.close()
        require(not worker.is_alive() and server.cleanup_complete,'Bridge/desktop cleanup incomplete')
        require(outcome==[True],f'Owned desktop runtime failed: {server.failure}')
        require(not lease_path.exists(),'Owned desktop cleanup retained presence')
        presence_directory.cleanup()


def main():
    if sys.platform!='linux':raise SystemExit('This opt-in check requires actual Linux/X11/fork.')
    from test_host import verify_versions
    verify_versions(Path(__file__).resolve().parents[1],Path(sys.executable))
    with isolated_display() as display_name:bridge_case(display_name)
    print('PASS actual isolated Linux Basic/WebSocket/new-pair/frame/input/EOF/reconnect/cleanup')


if __name__=='__main__':main()
