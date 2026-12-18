"""Actual source virtual-audio provisioning, starting with no virtual devices.

Private Unix-only daemon/cookie/configuration. It does not configure or stop an
existing user daemon, defaults, device or application stream.
"""
import json
from pathlib import Path
import subprocess
import tempfile

from test_linux_audio import isolated_pulse
from test_linux_desktop import require
from csos_host.virtual_audio import setup


def pactl(*args):
    return subprocess.check_output(['pactl',*args],text=True,timeout=5).strip()


def rows(kind):return json.loads(pactl('--format=json','list',kind))


def find(kind,name):return next(row for row in rows(kind) if row['name']==name)


def main():
    version=subprocess.check_output(['pulseaudio','--version'],text=True).strip()
    with isolated_pulse(devices=False),tempfile.TemporaryDirectory(prefix='csos-virtual-') as name:
        config=Path(name)/'config';marker=config/'cardputer-codespace-os/audio-defaults.json'
        require(not rows('sinks') and not rows('sources'),'Test daemon was not initially empty')
        # A conflicting reserved feed produces a real partial-setup failure.
        wrong=pactl('load-module','module-null-sink','sink_name=csos_mic_feed','rate=48000','channels=2')
        try:setup(config)
        except ValueError:pass
        else:raise AssertionError('Conflicting virtual feed was accepted')
        require(not marker.exists(),'Failed setup claimed defaults were configured')
        output=find('sinks','csos_output');output_owner=output['owner_module']
        require(find('sinks','csos_mic_feed')['owner_module']==int(wrong),'Setup replaced a conflicting device')
        pactl('unload-module',wrong)  # Only this private harness repairs its fixture.
        require(setup(config),'Retry did not complete source virtual devices')
        require(find('sinks','csos_output')['owner_module']==output_owner,'Retry recreated the complete output')
        info=json.loads(pactl('--format=json','info'))
        require(info['default_sink_name']=='csos_output' and info['default_source_name']=='csos_microphone','Source defaults not observed')
        require(marker.stat().st_mode&0o777==0o600,'Defaults marker is not private')
        modules=rows('modules')
        for sink in ('csos_output','csos_mic_feed'):
            # pactl16.1 module JSON omits index (unlike sink/source JSON).
            # These are our own fixed, whitespace-free module arguments.
            module=next(row for row in modules if row['name']=='module-null-sink' and
                        'sink_name='+sink in row['argument'].split())
            require('norewinds=1' in module['argument'],'Source low-rewind device setup missing')
        # Recover while the configured default is still the virtual microphone,
        # then separately check preservation of a deliberately changed default.
        pactl('unload-module',str(find('sources','csos_microphone')['owner_module']))
        pactl('unload-module',str(find('sinks','csos_mic_feed')['owner_module']))
        require(setup(config),'Default microphone recovery failed')
        info=json.loads(pactl('--format=json','info'))
        require(info['default_source_name']=='csos_microphone','Configured default microphone was lost on recovery')
        pactl('load-module','module-null-sink','sink_name=operator_sink','rate=16000','channels=1')
        pactl('set-default-sink','operator_sink');pactl('set-default-source','operator_sink.monitor')
        count=len(rows('modules'));before=marker.read_bytes()
        require(setup(config),'Repeat setup failed')
        require(len(rows('modules'))==count and marker.read_bytes()==before,'Repeat setup duplicated devices/marker')
        def operator_defaults():
            info=json.loads(pactl('--format=json','info'))
            require(info['default_sink_name']=='operator_sink' and info['default_source_name']=='operator_sink.monitor','Operator defaults lost')
        operator_defaults()
        # Real misrouted source is refused without an automatic unload/repair.
        pactl('unload-module',str(find('sources','csos_microphone')['owner_module']))
        invalid=pactl('load-module','module-remap-source','master=operator_sink.monitor','source_name=csos_microphone')
        try:setup(config)
        except ValueError:pass
        else:raise AssertionError('Wrong microphone master accepted')
        require(find('sources','csos_microphone')['owner_module']==int(invalid),'Setup replaced the mismatched source')
        operator_defaults()
        pactl('unload-module',invalid)
        pactl('unload-module',str(find('sinks','csos_mic_feed')['owner_module']))
        require(setup(config),'Missing-device recovery failed')
        operator_defaults()
        require(find('sinks','csos_output')['owner_module']==output_owner,'Recovery replaced the complete output')
        print(json.dumps({'actual_pulse':version,'initially_empty':True,'source_devices':True,
                          'norewinds':True,'partial_failure_retry':True,'defaults_readback':True,
                          'operator_preservation':True,'wrong_master_refused':True,'missing_device_recovery':True,
                          'default_microphone_recovery':True}))


if __name__=='__main__':main()
