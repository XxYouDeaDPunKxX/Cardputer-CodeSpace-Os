"""Source virtual-device/default provisioning through the real CLI seam."""
import contextlib
import json
import os
from pathlib import Path
import subprocess
import tempfile
import unittest
from unittest.mock import patch

from csos_host import virtual_audio as audio


class PulseFixture:
    # Field names follow tagged pactl16.1 JSON and remap-source proplist.h.
    def __init__(self):
        self.sinks={};self.sources={};self.commands=[];self.loads=0;self.fail_load=None
        self.default_sink='operator-output';self.default_source='operator-input'
        self.server='unix:/fixture/native';self.ignore_default=False

    def run(self,command,*,check,capture_output,text,env):
        assert check and capture_output and text and env['LC_ALL']=='C'
        self.commands.append(command)
        def result(value=''):return subprocess.CompletedProcess(command,0,stdout=value,stderr='')
        if command[0]=='pulseaudio':return result()
        assert command[0]=='pactl'
        args=command[1:]
        if args[:2]==['--format=json','info']:
            return result(json.dumps({'server_string':self.server,'server_version':'16.1',
                                     'default_sink_name':self.default_sink,'default_source_name':self.default_source}))
        if args[:2]==['--format=json','list']:
            return result(json.dumps(list((self.sinks if args[2]=='sinks' else self.sources).values())))
        if args[0]=='load-module':
            self.loads+=1
            if self.loads==self.fail_load:raise subprocess.CalledProcessError(1,command)
            values=dict(arg.split('=',1) for arg in args[2:])
            driver=args[1]+'.c'
            def row(name):return {'index':self.loads,'name':name,'driver':driver,'sample_specification':'s16le 1ch 16000Hz',
                                  'channel_map':'mono','owner_module':self.loads,'properties':{}}
            if args[1]=='module-null-sink':
                name=values['sink_name'];sink=row(name);sink['monitor_source']=name+'.monitor'
                self.sinks[name]=sink;self.sources[name+'.monitor']=row(name+'.monitor')
                self.sources[name+'.monitor']['monitor_source']=name
            elif args[1]=='module-remap-source':
                name=values['source_name'];self.sources[name]=row(name)
                self.sources[name]['properties']['device.master_device']=values['master']
            else:raise AssertionError('Unexpected module')
            return result(str(self.loads)+'\n')
        if args[0]=='set-default-sink':
            if not self.ignore_default:self.default_sink=args[1]
            return result()
        if args[0]=='set-default-source':
            if not self.ignore_default:self.default_source=args[1]
            return result()
        raise AssertionError('Unexpected Pulse operation: '+str(args))


class VirtualAudioTests(unittest.TestCase):
    def setUp(self):
        self.temporary=tempfile.TemporaryDirectory();self.addCleanup(self.temporary.cleanup)
        self.config=Path(self.temporary.name)/'config';self.pulse=PulseFixture()
        self.marker=self.config/'cardputer-codespace-os/audio-defaults.json'
        environment=patch.dict(os.environ,{},clear=True);environment.start();self.addCleanup(environment.stop)
        seam=patch.object(audio.subprocess,'run',side_effect=self.pulse.run);seam.start();self.addCleanup(seam.stop)
        if os.name!='posix':
            lock=patch.object(audio,'_locked',return_value=contextlib.nullcontext())
            lock.start();self.addCleanup(lock.stop)

    def test_initial_setup_observes_source_virtual_devices_before_default_marker(self):
        self.assertTrue(audio.setup(self.config))
        self.assertEqual(self.pulse.default_sink,'csos_output')
        self.assertEqual(self.pulse.default_source,'csos_microphone')
        self.assertEqual(self.pulse.sources['csos_microphone']['properties']['device.master_device'],'csos_mic_feed.monitor')
        self.assertTrue(self.marker.is_file())
        loads=[c for c in self.pulse.commands if 'load-module' in c]
        self.assertEqual(len(loads),3)
        for command in loads[:2]:
            self.assertIn('norewinds=1',command);self.assertIn('rate=16000',command);self.assertIn('channels=1',command)

    def test_repeat_preserves_operator_defaults_and_unknown_devices(self):
        audio.setup(self.config);before=self.marker.read_bytes()
        self.pulse.default_sink='operator-output';self.pulse.default_source='operator-input'
        self.pulse.sinks['other-device']={'name':'other-device'}
        self.assertTrue(audio.setup(self.config))
        self.assertEqual(self.pulse.loads,3)
        self.assertEqual((self.pulse.default_sink,self.pulse.default_source),('operator-output','operator-input'))
        self.assertIn('other-device',self.pulse.sinks);self.assertEqual(self.marker.read_bytes(),before)

    def test_partial_load_keeps_complete_device_without_claiming_defaults_and_retry_finishes(self):
        self.pulse.fail_load=2
        with self.assertRaises(subprocess.CalledProcessError):audio.setup(self.config)
        self.assertFalse(self.marker.exists());self.assertEqual(set(self.pulse.sinks),{'csos_output'})
        self.pulse.fail_load=None
        self.assertTrue(audio.setup(self.config))
        self.assertEqual(set(self.pulse.sinks),{'csos_output','csos_mic_feed'})
        self.assertEqual(self.pulse.loads,4)

    def test_wrong_existing_device_is_not_unloaded_or_replaced(self):
        audio.setup(self.config)
        for data,key,value in ((self.pulse.sinks['csos_output'],'sample_specification','s16le 2ch 48000Hz'),
                               (self.pulse.sinks['csos_output'],'driver','module-alsa-sink.c'),
                               (self.pulse.sources['csos_microphone']['properties'],'device.master_device','unrelated.monitor')):
            before=data[key];data[key]=value
            with self.subTest(key=key),self.assertRaises(ValueError):audio.setup(self.config)
            data[key]=before
        self.assertEqual(self.pulse.loads,3)
        self.assertFalse(any('unload-module' in c for c in self.pulse.commands))

    def test_default_command_success_without_observed_change_cannot_commit(self):
        self.pulse.ignore_default=True
        with self.assertRaises(ValueError):audio.setup(self.config)
        self.assertFalse(self.marker.exists())

    def test_explicit_target_does_not_start_another_daemon_and_tcp_is_rejected(self):
        os.environ['PULSE_SERVER']='unix:/fixture/native'
        self.assertTrue(audio.setup(self.config))
        self.assertFalse(any(c[0]=='pulseaudio' for c in self.pulse.commands))
        self.pulse.server='tcp:127.0.0.1:4713'
        with self.assertRaises(ValueError):audio.setup(self.config)
        self.assertEqual(self.pulse.loads,3)

    def test_invalid_marker_cannot_silently_reset_operator_defaults(self):
        audio.setup(self.config);self.pulse.commands.clear()
        self.marker.write_text('{"version":true,"audio_defaults":"cardputer-codespace-os"}')
        with self.assertRaises(ValueError):audio.setup(self.config)
        self.assertEqual(self.pulse.commands,[])


if __name__=='__main__':unittest.main()
