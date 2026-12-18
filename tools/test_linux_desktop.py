"""Opt-in real Linux/Xvfb/MSS/XTEST and paired socket qualification.

Creates its own authorized X display/window and ephemeral loopback listener.
Does not use or replace an existing desktop, service, configuration or PIN.
"""
import hmac
from contextlib import contextmanager
import io
import json
import os
from pathlib import Path
import secrets
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
from threading import Thread
import time
import zlib


def require(condition,message):
    if not condition:raise AssertionError(message)


def wait_for(predicate,message,timeout=5):
    deadline=time.monotonic()+timeout
    while time.monotonic()<deadline:
        if predicate():return
        time.sleep(.02)
    raise AssertionError(message)


def exact(peer,size):
    result=bytearray()
    while len(result)<size:
        chunk=peer.recv(size-len(result))
        require(chunk,'Unexpected paired socket EOF')
        result.extend(chunk)
    return bytes(result)


def authenticate(peer,pin,role=1,capabilities=31):
    from csos_host import protocol
    hello=exact(peer,29)
    require(hello[:5]==b'CSOS\1','Wrong protocol challenge')
    offered=struct.unpack_from('<I',hello,25)[0]
    require(offered==(63|protocol.IMAGE_ADMISSION),'Unexpected actual host capabilities')
    requested=capabilities if role else 0
    prefix=b'CSOC\1'+struct.pack('<BHHIII',role,320,240,8192 if role else 16384,requested,7)
    peer.sendall(prefix+hmac.digest(pin.encode('ascii'),hello+prefix,'sha256'))
    header=exact(peer,8)
    require(header[:2]==b'O\0','Authentication rejected')
    body=exact(peer,struct.unpack_from('<H',header,2)[0])
    # Acceptance reports actual Linux geometry, not the requested panel size.
    facts=struct.unpack_from('<BHHII',body)
    require(facts==(role,640,480,requested,7),f'Incorrect acceptance facts: {facts}')
    session=struct.unpack_from('<I',hello,5)[0]
    require(struct.unpack_from('<I',header,4)[0]==session,'Acceptance session mismatch')
    return protocol.RecordContext(session,requested)


def send(peer,context,kind,payload=b''):
    from csos_host import protocol
    peer.sendall(protocol.record_header(ord(kind),len(payload),'client',context)+payload)


def frame(peer,context,canvas,deadline=None):
    from csos_host import protocol
    from PIL import Image
    counts={'jpeg':0,'lossless':0}
    if deadline is None:deadline=time.monotonic()+8
    while True:
        remaining=deadline-time.monotonic()
        if remaining<=0:raise TimeoutError('No complete frame within the qualification deadline')
        peer.settimeout(min(5.,remaining))
        header=protocol.parse_record_header(exact(peer,8),'host',context)
        payload=exact(peer,header.size)
        protocol.validate_record(header,payload,'host',context)
        kind=chr(header.kind)
        if kind in 'TJ':
            x,y,width,height,size=struct.unpack_from('<HHHHI',payload)
            encoded=payload[12:]
            require(len(encoded)==size,'Incorrect image body')
            if kind=='T':
                with Image.open(io.BytesIO(encoded)) as image:
                    require(image.size==(width,height),'Wrong JPEG dimensions')
                    canvas.paste(image.convert('RGB'),(x,y))
                counts['jpeg']+=1
            else:
                raw=zlib.decompress(encoded)
                require(len(raw)==width*height*2,'Wrong repaired RGB565 size')
                counts['lossless']+=1
        elif kind=='F':
            number=struct.unpack_from('<I',payload)[0]
            send(peer,context,'A',struct.pack('<I',number))
            return number,counts
        else:
            require(kind=='H','Unexpected actual desktop record')
            send(peer,context,'P')


def desktop_case(display_name,regional):
    from Xlib import X,XK,display
    from PIL import Image
    from csos_host.server import DesktopServer,HostConfig
    observation=display.Display(display_name)
    root=observation.screen().root
    window=root.create_window(0,0,640,480,0,observation.screen().root_depth,X.InputOutput,
                              X.CopyFromParent,background_pixel=0x2050a0,
                              event_mask=X.KeyPressMask|X.KeyReleaseMask|X.ButtonPressMask|X.ButtonReleaseMask)
    window.map();window.set_input_focus(X.RevertToParent,X.CurrentTime);observation.sync()
    pin=secrets.token_hex(16)
    server=DesktopServer(HostConfig(display_name,pin,fps=20,stretch=False,
                                   regional_video=regional,adaptive_rectangles=regional))
    listener=socket.create_server(('127.0.0.1',0))
    result=[]
    thread=Thread(target=lambda:result.append(server.run(listener)),daemon=True)
    thread.start();peer=None
    try:
        with socket.create_connection(listener.getsockname(),timeout=5) as probe:
            authenticate(probe,pin,0)
            # The existing probe contract leaves acceptance readable until
            # the client closes; no producer or server-owned early EOF.
            probe.settimeout(.2)
            try:
                probe.recv(1)
                raise AssertionError('Accepted probe emitted data or closed before the client')
            except TimeoutError:pass
        peer=socket.create_connection(listener.getsockname(),timeout=5)
        context=authenticate(peer,pin)
        canvas=Image.new('RGB',(320,240))
        first,counts=frame(peer,context,canvas)
        require(first==1 and counts['jpeg']>0,'Missing first real captured frame')
        red,green,blue=canvas.getpixel((40,40))
        require(abs(red-32)<12 and abs(green-80)<12 and abs(blue-160)<12,'JPEG does not show the actual X window')
        send(peer,context,'K',b'\1a');send(peer,context,'K',b'\0a')
        send(peer,context,'D',struct.pack('<IHHB',first,160,120,0))
        events=[]
        def input_observed():
            observation.sync()
            while observation.pending_events():events.append(observation.next_event())
            keycode=observation.keysym_to_keycode(XK.string_to_keysym('a'))
            return (any(e.type==X.KeyPress and e.detail==keycode for e in events) and
                    any(e.type==X.KeyRelease and e.detail==keycode for e in events) and
                    any(e.type==X.ButtonPress and e.detail==1 for e in events) and
                    any(e.type==X.ButtonRelease and e.detail==1 for e in events))
        wait_for(input_observed,'Actual XTEST key/click events were not delivered')
        pointer=root.query_pointer()
        require((pointer.root_x,pointer.root_y)==(320,240),'Touch did not use the acknowledged frame transform')
        send(peer,context,'Y',b'\1')
        # Source Y enables repair of subsequent JPEG coverage. Change actual
        # X pixels after activation instead of inventing an implicit refresh.
        window.change_attributes(background_pixel=0x904020)
        window.clear_area(0,0,640,480);observation.sync()
        repaired=0;deadline=time.monotonic()+6
        while not repaired and time.monotonic()<deadline:
            _,parts=frame(peer,context,canvas,deadline);repaired+=parts['lossless']
        require(repaired>0,'No actual lossless repair after Y1')
        send(peer,context,'K',b'\1shift')
        shift=observation.keysym_to_keycode(XK.string_to_keysym('Shift_L'))
        def held():
            observation.sync();keys=observation.query_keymap()
            return bool(keys[shift//8] & (1<<(shift%8)))
        wait_for(held,'Actual Shift did not become held')
        peer.close();peer=None
        wait_for(lambda:not held(),'Peer EOF did not release actual held Shift')
        with socket.create_connection(listener.getsockname(),timeout=5) as reconnect:
            newer=authenticate(reconnect,pin)
            require(newer.session!=context.session,'Reconnect reused old wire identity')
            number,parts=frame(reconnect,newer,canvas)
            require(number==1 and parts['jpeg']>0,'Reconnect did not create a fresh image')
            send(reconnect,newer,'K',b'\1b');send(reconnect,newer,'K',b'\0b')
            code=observation.keysym_to_keycode(XK.string_to_keysym('b'))
            def reconnected_input():
                observation.sync()
                while observation.pending_events():events.append(observation.next_event())
                return (any(e.type==X.KeyPress and e.detail==code for e in events) and
                        any(e.type==X.KeyRelease and e.detail==code for e in events))
            wait_for(reconnected_input,'Reconnect did not regain actual keyboard control')
        print(json.dumps({'mode':'regional-adaptive' if regional else 'global',
                          'actual_capture':True,'xtest_key_click':True,'lossless_regions':repaired,
                          'held_release':True,'reconnect':True}))
    finally:
        if peer is not None:peer.close()
        server.request_close();thread.join(5)
        window.destroy();observation.sync();observation.close()
        require(not thread.is_alive() and result==[True] and server.cleanup_complete and server.failure is None,
                'Actual Linux host cleanup failed')


@contextmanager
def isolated_display():
    if sys.platform!='linux':raise SystemExit('This opt-in check requires actual Linux/X11 tools.')
    for tool in ('Xvfb','xauth'):
        if not shutil.which(tool):raise SystemExit('Missing required Linux tool: '+tool)
    with tempfile.TemporaryDirectory(prefix='csos-linux-') as directory:
        authority=Path(directory)/'Xauthority';authority.touch(mode=0o600)
        number=next(n for n in range(100,200) if not Path(f'/tmp/.X11-unix/X{n}').exists() and not Path(f'/tmp/.X{n}-lock').exists())
        display_name=f':{number}'
        subprocess.run(['xauth','-f',str(authority)],input=f'add {display_name} MIT-MAGIC-COOKIE-1 {secrets.token_hex(16)}\nexit\n',
                       text=True,stdout=subprocess.DEVNULL,check=True)
        before={key:os.environ.get(key) for key in ('DISPLAY','XAUTHORITY')}
        os.environ.update(DISPLAY=display_name,XAUTHORITY=str(authority))
        with (Path(directory)/'xvfb.log').open('wb') as log:
            child=subprocess.Popen(['Xvfb',display_name,'-screen','0','640x480x24','-nolisten','tcp','-auth',str(authority)],stdout=log,stderr=log)
            try:
                from Xlib import display
                def ready():
                    require(child.poll() is None,'Owned Xvfb exited during startup')
                    try:connection=display.Display(display_name)
                    except Exception:return False
                    connection.close();return True
                wait_for(ready,'Owned X display did not become ready')
                yield display_name
            finally:
                child.terminate()
                try:child.wait(timeout=5)
                except subprocess.TimeoutExpired:child.kill();child.wait(timeout=5)
                for key,value in before.items():
                    if value is None:os.environ.pop(key,None)
                    else:os.environ[key]=value


def main():
    from test_host import verify_versions
    verify_versions(Path(__file__).resolve().parents[1],Path(sys.executable))
    with isolated_display() as display_name:
        for regional in (False,True):desktop_case(display_name,regional)
    print('PASS actual isolated Linux capture/input/paired socket/repair/reconnect/cleanup')


if __name__=='__main__':main()
