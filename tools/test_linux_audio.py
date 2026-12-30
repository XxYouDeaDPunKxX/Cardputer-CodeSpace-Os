"""Opt-in actual PulseAudio/PCM/new-pair qualification on a private X display.

Owns a separate Unix-only PulseAudio daemon, cookie and virtual devices. No
existing daemon, defaults, desktop, service or personal configuration is used.
"""
import array
from contextlib import contextmanager
import json
import math
import os
from pathlib import Path
import secrets
import select
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
from threading import Thread
import time
from test_linux_desktop import isolated_display,require,wait_for,exact,authenticate,send,frame


@contextmanager
def child(command, *, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL):
    process=subprocess.Popen(command,stdin=stdin,stdout=stdout,stderr=stderr,bufsize=0)
    try:yield process
    finally:
        if process.poll() is None:process.terminate()
        try:process.wait(timeout=5)
        except subprocess.TimeoutExpired:process.kill();process.wait(timeout=5)
        for stream in (process.stdin,process.stdout):
            if stream:stream.close()


@contextmanager
def isolated_pulse(*,devices=True):
    with tempfile.TemporaryDirectory(prefix='csos-pulse-') as directory:
        root=Path(directory);runtime=root/'runtime';runtime.mkdir(mode=0o700)
        state=root/'state';state.mkdir(mode=0o700)
        cookie=root/'cookie';cookie.write_bytes(secrets.token_bytes(256));cookie.chmod(0o600)
        native=runtime/'native'
        environment=dict(PULSE_SERVER='unix:'+str(native),PULSE_RUNTIME_PATH=str(runtime),
                         PULSE_STATE_PATH=str(state),PULSE_COOKIE=str(cookie))
        before={key:os.environ.get(key) for key in environment}
        os.environ.update(environment)
        try:
            modules=(['--load=module-null-sink sink_name=csos_output rate=16000 channels=1',
                      '--load=module-null-sink sink_name=csos_mic_feed rate=16000 channels=1',
                      '--load=module-remap-source master=csos_mic_feed.monitor source_name=csos_microphone'] if devices else [])
            with (root/'pulse.log').open('wb') as log, child(['pulseaudio','--daemonize=no','--exit-idle-time=-1','--use-pid-file=no','-n',
                        '--load=module-native-protocol-unix socket='+str(native)+' auth-cookie='+str(cookie),*modules],stderr=log) as daemon:
                def ready():
                    require(daemon.poll() is None,'Owned PulseAudio exited: '+(root/'pulse.log').read_text()[-2000:])
                    if not native.exists():return False
                    return subprocess.run(['pactl','info'],stdout=subprocess.DEVNULL,
                                          stderr=subprocess.DEVNULL,timeout=1).returncode==0
                wait_for(ready,'Owned PulseAudio did not become ready')
                yield
        finally:
            for key,value in before.items():
                if value is None:os.environ.pop(key,None)
                else:os.environ[key]=value


def record(peer, context, timeout=.02):
    from csos_host import protocol
    if not select.select([peer],[],[],timeout)[0]:return None
    peer.settimeout(2)
    header=protocol.parse_record_header(exact(peer,8),'host',context)
    payload=exact(peer,header.size);protocol.validate_record(header,payload,'host',context)
    kind=chr(header.kind)
    if kind=='F':send(peer,context,'A',payload[:4])
    if kind=='H':send(peer,context,'P')
    return kind,payload


def until(peer, context, kind):
    deadline=time.monotonic()+8
    while time.monotonic()<deadline:
        result=record(peer,context)
        if result is not None and result[0]==kind:return result[1]
    raise TimeoutError('No matching actual media record before test deadline')


def pulse_inputs():
    result=subprocess.run(['pactl','--format=json','list','sink-inputs'],
                          capture_output=True,text=True,timeout=1,check=True)
    return json.loads(result.stdout)


def pcm_command(command, device):
    return [command]+(['--playback'] if command=='pacat' else [])+['--raw','--format=s16le','--rate=12000','--channels=1',
            '--latency-msec=30','--process-time-msec=10','--device='+device]


def microphone_epoch(peer, context, token, epoch, recorder):
    send(peer,context,'u',struct.pack('<HHB',token,epoch,1))
    require(until(peer,context,'i')==struct.pack('<HHB',token,epoch,1),'Missing request-only i1')
    if epoch>1:
        send(peer,context,'m',struct.pack('<HHI',token,epoch-1,99)+bytes([255])*120)
    # A real Pulse stream may exist now; no current PCM has yet been supplied.
    deadline=time.monotonic()+.12
    while time.monotonic()<deadline:
        result=record(peer,context)
        require(result is None or result[0]!='i' or result[1]!=struct.pack('<HHB',token,epoch,2),
                'Linux ready was claimed without current-generation PCM')
    encoded=255 if epoch==1 else 0
    sequence=0;ack=False;observed=False;pending=bytearray();samples_seen=0
    minimum=32767;maximum=-32768;deadline=time.monotonic()+8
    while time.monotonic()<deadline:
        send(peer,context,'m',struct.pack('<HHI',token,epoch,sequence)+bytes([encoded])*120);sequence+=1
        result=record(peer,context,.01)
        if result is not None and result[0]=='i':
            require(result[1]!=struct.pack('<HHB',token,epoch,3),'Actual Linux microphone failed')
            if result[1]==struct.pack('<HHB',token,epoch,2):ack=True
        if select.select([recorder.stdout],[],[],0)[0]:
            raw=os.read(recorder.stdout.fileno(),8192);require(raw,'Owned virtual microphone recorder exited')
            pending.extend(raw);count=len(pending)//2*2
            samples=struct.unpack('<'+'h'*(count//2),pending[:count]);del pending[:count]
            if samples:
                minimum=min(minimum,min(samples));maximum=max(maximum,max(samples));samples_seen+=len(samples)
                observed=maximum>1000 if epoch==1 else minimum<-1000
        if ack and observed:break
    require(ack and observed,'Current microphone PCM did not reach actual csos_microphone')
    send(peer,context,'u',struct.pack('<HHB',token,epoch,0))
    require(until(peer,context,'i')==struct.pack('<HHB',token,epoch,0),'Missing cleaned-up microphone i0')
    name=f'CSOS_MIC_{token}_{epoch}'
    wait_for(lambda:not any(row.get('properties',{}).get('media.name')==name for row in pulse_inputs()),
             'Stopped pacat remained registered in PulseAudio')
    return dict(epoch=epoch,pcm_samples=samples_seen,minimum=minimum,maximum=maximum,
                ready_after_pcm=True,stop_verified=True)


def media_case(display_name):
    from PIL import Image
    from csos_host.audio_signal import AudioCodec
    from csos_host.server import DesktopServer,HostConfig
    pin=secrets.token_hex(16)
    server=DesktopServer(HostConfig(display_name,pin,fps=20,stretch=False))
    listener=socket.create_server(('127.0.0.1',0));outcome=[]
    worker=Thread(target=lambda:outcome.append(server.run(listener)))
    worker.start();peer=None
    try:
        peer=socket.create_connection(listener.getsockname(),timeout=5)
        context=authenticate(peer,pin,capabilities=63)
        frame(peer,context,Image.new('RGB',(320,240)))
        send(peer,context,'a',b'\x05')
        version,rate,token=struct.unpack('<BHH',until(peer,context,'a'))
        require((version,rate)==(5,12000) and token!=0,'Wrong actual duplex profile')
        send(peer,context,'a',b'\x05')
        require(until(peer,context,'a')==struct.pack('<BHH',5,12000,token),'Duplicate profile changed identity')
        send(peer,context,'U',b'\1');codec=AudioCodec()
        tone=array.array('h',(round(math.sin(2*math.pi*500*i/12000)*8000) for i in range(240)))
        if sys.byteorder!='little':tone.byteswap()
        pcm=tone.tobytes();playback=False;deadline=time.monotonic()+8
        with child(pcm_command('pacat','csos_output'),stdin=subprocess.PIPE) as writer:
            os.set_blocking(writer.stdin.fileno(),False)
            while time.monotonic()<deadline:
                require(writer.poll() is None,'Owned playback fixture exited')
                try:require(os.write(writer.stdin.fileno(),pcm)==len(pcm),'Partial fixture PCM write')
                except BlockingIOError:pass
                result=record(peer,context,.02)
                if result is not None and result[0]=='S':
                    samples=struct.unpack('<240h',codec.decode(result[1][2:]))
                    if min(samples)<-1000 and max(samples)>1000:playback=True;break
            require(playback,'Actual csos_output PCM did not reach paired S')
        send(peer,context,'U',b'\0')
        with child(pcm_command('parec','csos_microphone'),stdout=subprocess.PIPE) as recorder:
            os.set_blocking(recorder.stdout.fileno(),False)
            epochs=[microphone_epoch(peer,context,token,n,recorder) for n in (1,2)]
        print(json.dumps(dict(profile=version,rate=rate,actual_pulse_playback=True,
                              actual_virtual_microphone=True,generations=epochs)))
    finally:
        if peer is not None:peer.close()
        server.request_close();worker.join(5)
        require(not worker.is_alive(),'Actual media server retained a live worker')
        require(server.cleanup_complete,'Actual media server cleanup incomplete')
        require(outcome==[True],f'Actual media server failed: {server.failure}')
        wait_for(lambda:not any(row.get('properties',{}).get('media.name','').startswith('CSOS_MIC_')
                                for row in pulse_inputs()),'Microphone subprocess survived session cleanup')


def main():
    if sys.platform!='linux':raise SystemExit('This opt-in check requires actual Linux/PulseAudio/X11.')
    for tool in ('pulseaudio','pactl','pacat','parec','Xvfb','xauth'):
        require(shutil.which(tool),'Missing required Linux tool: '+tool)
    from test_host import verify_versions
    verify_versions(Path(__file__).resolve().parents[1],Path(sys.executable))
    print(subprocess.run(['pulseaudio','--version'],capture_output=True,text=True,check=True).stdout.strip())
    with isolated_display() as display_name:
        with isolated_pulse():media_case(display_name)
    print('PASS actual isolated Linux duplex PCM/paired sockets/generations/readiness/cleanup')


if __name__=='__main__':main()
