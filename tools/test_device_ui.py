"""Drive an identified diagnostic firmware through its real input/UI loop.

No flashing, chip erase, synthetic touch or saved-setting changes. Run with the
selected SDK Python (pySerial installed). Raw captures stay private.
"""
import argparse
from datetime import datetime,timezone
import hashlib
import json
from pathlib import Path
import re
import time

class DeviceFailure(RuntimeError):pass

class Device:
    def __init__(self,port,capture,actions,image):
        self.port=port;self.capture=capture;self.actions=actions;self.image=image
        self.sequence=0;self.started=False;self.minimum_stack=None;self.last=None;self.buffer=b''
    def record(self,**values):
        self.actions.write(json.dumps({'utc':datetime.now(timezone.utc).isoformat(),**values})+'\n')
        self.actions.flush()
    def request(self,operation=0,key=0,timeout=5):
        self.sequence+=1;sequence=self.sequence
        data=f'T1 {sequence} {operation} {key}\n'.encode()
        self.record(request=sequence,operation=operation,key=key)
        if self.port.write(data)!=len(data):raise DeviceFailure('Incomplete diagnostic request write')
        deadline=time.monotonic()+timeout
        while time.monotonic()<deadline:
            if b'\n' not in self.buffer:
                chunk=self.port.readline()
                if not chunk:continue
                self.capture.write(chunk);self.capture.flush();self.buffer+=chunk
                if len(self.buffer)>4096:raise DeviceFailure('Oversized device log record')
                if b'\n' not in self.buffer:continue
            line,self.buffer=self.buffer.split(b'\n',1)
            text=line.decode('utf-8',errors='replace').strip()
            if re.search(r'stack overflow|Guru Meditation|assert failed|CORRUPT HEAP|Task watchdog|Rebooting',text,re.I):
                self.record(failure='device-crash',request=sequence)
                raise DeviceFailure('Device panic/reset: see private USB capture')
            if self.started and 'ESP-ROM:' in text:raise DeviceFailure('Device rebooted during the test')
            if not text.startswith('T1 '):continue
            try:
                pairs=text[3:].split();row=dict(pair.split('=',1) for pair in pairs)
                keys={'n','ok','type','page','item','part','rev','stack','free','min','largest','image'}
                if set(row)!=keys or len(pairs)!=len(keys):raise ValueError()
                image=row.pop('image')
                if not re.fullmatch('[0-9a-f]{16}',image):raise ValueError()
                row={name:int(value) for name,value in row.items()}
                if any(value<0 or value>0xffffffff for value in row.values()):raise ValueError()
            except (ValueError,TypeError):raise DeviceFailure('Malformed diagnostic observation') from None
            if row['n']!=sequence:continue
            if image!=self.image:raise DeviceFailure('Observed firmware does not match the selected ELF')
            if row['ok']!=1:raise DeviceFailure('Diagnostic input refused or physical activity aborted automation')
            self.started=True;self.last=row
            self.minimum_stack=row['stack'] if self.minimum_stack is None else min(self.minimum_stack,row['stack'])
            self.record(observation=row)
            if not row['stack']:raise DeviceFailure('Application stack watermark reached zero; see USB capture')
            return row
        raise DeviceFailure(f'No diagnostic response for request {sequence}; see last action and USB capture')
    def wait(self,timeout=8,different_revision=None,**expected):
        deadline=time.monotonic()+timeout
        while time.monotonic()<deadline:
            row=self.request()
            if row['rev'] and row['rev']!=different_revision and all(row[name]==value for name,value in expected.items()):return row
            time.sleep(.04)
        raise DeviceFailure('Displayed page did not reach '+json.dumps(expected,sort_keys=True))
    def tap(self,key,hold=.05):
        self.request(1,key);time.sleep(hold);return self.request(2,key)
    def home(self):
        for _ in range(8):
            row=self.request()
            if row['type']==1:return self.wait(type=1)
            self.tap(43 if row['type'] in (3,4) else 0)
            time.sleep(.15)
        raise DeviceFailure('Could not return to Home using the existing Esc route')
    def root(self):
        shown=self.home()
        if shown['item']!=1:self.tap(14);self.wait(type=1,item=1)
        self.tap(41);return self.wait(type=2,page=2,item=0)
    def select(self,page,index):
        row=self.wait(type=2,page=page)
        for _ in range(row['part']+1):
            if row['item']==index:return row
            wanted=(row['item']+1)%row['part']
            self.tap(53);row=self.wait(type=2,page=page,item=wanted)
        raise DeviceFailure('Menu selection did not reach the requested existing row')
    def group(self,index,page):
        self.root();self.select(2,index);self.tap(41);return self.wait(type=2,page=page,item=0)

def local_suite(device,case):
    """Existing menu graph. State-changing confirmations are never submitted."""
    case('Home and Tools',lambda:device.root())
    for group_index,page,count in ((0,3,5),(1,4,10),(2,5,5),(3,6,6),(4,7,5)):
        def navigate(group_index=group_index,page=page,count=count):
            device.group(group_index,page)
            for index in range(count):device.select(page,index)
            device.tap(39);device.wait(type=2,page=page,item=count-2)
            device.tap(0);device.wait(type=2,page=2,item=group_index)
        case(f'Menu {page}: all {count} rows and return',navigate)
    for index,name in ((1,'GitHub access'),(2,'Service access'),(3,'Desktop access')):
        def editor(index=index):
            device.group(0,3);device.select(3,index);device.tap(41);device.wait(type=4,page=1)
            device.tap(43);device.wait(type=1)
        case(name+' open/cancel',editor)
    def networks():
        device.group(0,3);device.select(3,0);device.tap(41);device.wait(type=3)
        device.tap(43);device.wait(type=1)
    case('Wi-Fi picker open/cancel',networks)
    for index in (0,1):
        def light(index=index):
            device.group(1,4);device.select(4,index);device.tap(41);device.wait(type=2,page=9)
            device.tap(0);device.wait(type=2,page=4,item=index)
        case(f'Brightness editor {index} open/back without changing value',light)
    for page,group_index,indexes in ((4,1,range(2,8)),(5,2,range(5)),(6,3,(3,4,5))):
        for index in indexes:
            def unavailable(page=page,group_index=group_index,index=index):
                device.group(group_index,page);device.select(page,index);device.tap(41)
                device.wait(type=2,page=page,item=index)
            case(f'Pre-session guarded action {page}/{index}',unavailable)
    def calibration():
        device.group(1,4);device.select(4,8);device.tap(41)
        initial=device.wait(type=8,page=2,item=0)
        device.tap(18);repeated=device.wait(type=8,page=2,item=0,different_revision=initial['rev'])
        if repeated['rev']==initial['rev']:raise DeviceFailure('R did not restart the calibration draft')
        device.tap(43);device.wait(type=8,page=0);device.tap(43);device.wait(type=1)
        device.root();device.tap(53);device.wait(type=2,page=2,item=1)
        device.tap(39);device.wait(type=2,page=2,item=0)
    case('Calibration entry/R/discard/Home/menu up-down',calibration)
    def guide():
        device.group(4,7);device.select(7,0);device.tap(41)
        for topic in range(13):
            shown=device.wait(type=5,page=topic,item=0)
            if not 0<shown['part']<128:raise DeviceFailure('Invalid guide part count')
            for part in range(shown['part']):
                device.wait(type=5,page=topic,item=part);device.tap(41)
            device.wait(type=5,page=topic,item=0);device.tap(53)
        device.wait(type=5,page=0,item=0);device.tap(0);device.wait(type=2,page=7)
    case('Guide: every part of all 13 topics and return',guide)
    diagnostic_suite(device,case)
    device.home()

def diagnostic_suite(device,case):
    """Reproduce the observed document/stack failure without unrelated routes."""
    # Help order differs from DiagnosticDocumentKind: Events precedes Measures.
    for index,kind in ((1,0),(2,2),(3,1),(4,3)):
        def document(index=index,kind=kind):
            device.group(4,7);device.select(7,index);device.tap(41)
            shown=device.wait(type=7,page=kind,item=0)
            if not 0<shown['part']<128:raise DeviceFailure('Invalid diagnostic document page count')
            for part in range(shown['part']):
                device.wait(type=7,page=kind,item=part);device.tap(53)
            device.tap(0);device.wait(type=2,page=7)
        case(f'Diagnostic document {kind}: all pages and return',document)
    device.home()

def main(argv=None):
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--port',required=True)
    parser.add_argument('--build',required=True,type=Path)
    parser.add_argument('--output',required=True,type=Path)
    selection=parser.add_mutually_exclusive_group()
    selection.add_argument('--probe-only',action='store_true')
    selection.add_argument('--diagnostics-only',action='store_true')
    args=parser.parse_args(argv)
    build=args.build.resolve(strict=True)
    description=json.loads((build/'project_description.json').read_text(encoding='utf-8'))
    elf=(build/description['app_elf']).resolve(strict=True)
    image=(build/description['app_bin']).resolve(strict=True)
    if not elf.is_relative_to(build) or not image.is_relative_to(build):parser.error('Artifacts must be inside the selected build')
    config=(build/'sdkconfig').read_text()
    if 'CONFIG_CSOS_UI_AUTOMATION=y' not in config:parser.error('The selected build is not a diagnostic UI image')
    import serial
    args.output.mkdir(mode=0o700,parents=True,exist_ok=False)
    report={'version':1,'port':args.port,'build':str(build),'cases':[],'passed':False,
            'elf_sha256':hashlib.sha256(elf.read_bytes()).hexdigest(),
            'bin_sha256':hashlib.sha256(image.read_bytes()).hexdigest(),
            'coverage':'actual diagnostic input/app/render/task/device path; physical switches/stylus pressure excluded',
            'deferred':['session Quick controls and real Linux effects','Wi-Fi association failure/rollback scenarios',
                        'persistent edit/forget/recovery fault injection','physical keyboard switches and stylus contact',
                        'calibration save/reload with real samples','audio/video quality and combined-load performance']}
    device=None
    try:
        with (args.output/'usb.log').open('wb') as capture,(args.output/'actions.jsonl').open('w',encoding='utf-8') as actions:
            port=serial.Serial(port=None,baudrate=115200,timeout=.2,write_timeout=1)
            port.dtr=False;port.rts=False;port.port=args.port
            with port:
                device=Device(port,capture,actions,report['elf_sha256'][:16])
                def case(name,run):
                    result={'name':name,'passed':False};report['cases'].append(result)
                    device.record(case=name);started=time.monotonic()
                    try:run();result['passed']=True
                    finally:
                        result['seconds']=round(time.monotonic()-started,3)
                        (args.output/'result.json').write_text(json.dumps(report,indent=2)+'\n')
                    print('PASS',name,flush=True)
                case('Identified diagnostic firmware responds',device.request)
                if args.diagnostics_only:diagnostic_suite(device,case)
                elif not args.probe_only:local_suite(device,case)
                report['minimum_observed_app_stack']=device.minimum_stack
                report['passed']=True
    except Exception as error:
        report['error_type']=type(error).__name__;report['error']=str(error)
        print('FAIL',str(error),flush=True)
    finally:
        if device is not None:
            report['minimum_observed_app_stack']=device.minimum_stack
            report['last_observation']=device.last
        (args.output/'result.json').write_text(json.dumps(report,indent=2)+'\n')
    return 0 if report['passed'] else 1
if __name__=='__main__':raise SystemExit(main())
