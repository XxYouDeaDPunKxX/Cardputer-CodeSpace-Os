"""Exercise the native media owner/actual processors/outbox using threaded SDK seams."""
import os
from pathlib import Path
import shutil
import subprocess
import tempfile


def main():
    root=Path(__file__).resolve().parents[1]
    cxx=os.environ.get('CXX') or shutil.which('g++')
    if not cxx:raise SystemExit('Set CXX to a C++17 compiler.')
    env=os.environ.copy();env['PATH']=str(Path(cxx).parent)+os.pathsep+env['PATH']
    core=root/'firmware/components/csos_core';device=root/'firmware/components/csos_device'
    parent=root/'.local/tests';parent.mkdir(parents=True,exist_ok=True)
    with tempfile.TemporaryDirectory(dir=parent) as directory:
        executable=Path(directory)/('media.exe' if os.name=='nt' else 'media')
        for enabled, telemetry, microphone_trace in ((0,0,0),(1,0,0),(0,1,0),(1,1,0),(0,0,1),(1,1,1)):
            subprocess.run([cxx,'-std=c++17','-pthread','-Wall','-Wextra','-Werror',f'-DCONFIG_CSOS_RX_EPISODES={enabled}',f'-DCONFIG_CSOS_MEDIA_TELEMETRY={telemetry}',
                            f'-DCONFIG_CSOS_MICROPHONE_TRACE={microphone_trace}',
                            '-I',str(root/'tests/native_media/idf'),'-I',str(root/'tests/native_transport/idf'),
                            '-I',str(root/'tests/native_transport'),'-I',str(root/'tests/native_fps/idf'),'-I',str(core/'include'),'-I',str(device/'include'),
                            str(root/'tests/native_media/media_test.cpp'),str(device/'desktop_audio.cpp'),str(device/'rx_audio_episode_device.cpp'),str(core/'rx_audio_episode.cpp'),str(device/'desktop_outbox.cpp'),str(device/'media_telemetry_device.cpp'),str(core/'media_telemetry.cpp'),
                            *[str(core/p) for p in ('audio_signal.cpp','audio_playback.cpp','audio_capture.cpp','desktop_uplink.cpp','desktop_protocol.cpp')],
                            '-o',str(executable)],check=True,env=env)
            subprocess.run([str(executable)],check=True,env=env,timeout=30)


if __name__=='__main__':main()
