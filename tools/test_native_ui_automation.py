"""Check the default-Off and optional USB hardware-test input boundary."""
from pathlib import Path
import os,shutil,subprocess,tempfile
def main():
    root=Path(__file__).resolve().parents[1]
    compiler=os.environ.get('CXX') or shutil.which('g++')
    if not compiler:raise SystemExit('Set CXX to a C++17 host compiler.')
    env=dict(os.environ);env['PATH']=str(Path(compiler).parent)+os.pathsep+env['PATH']
    with tempfile.TemporaryDirectory(dir=root/'.local/tests') as directory:
        exe=Path(directory)/'ui-automation.exe'
        includes=('tests/native_ui_automation/idf','tests/native_usb_health/idf','tests/native_microphone_trace/idf',
                  'tests/native_media/idf','tests/native_trace/idf','tests/native_transport','tests/native_transport/idf',
                  'firmware/components/csos_device/include','firmware/components/csos_core/include')
        args=[compiler,'-std=c++17','-Wall','-Wextra','-Werror','-DCONFIG_CSOS_UI_AUTOMATION=1','-DCONFIG_CSOS_USB_HEALTH=1']
        for path in includes:args+=['-I',str(root/path)]
        args += [str(root/'tests/native_ui_automation/automation_test.cpp'),str(root/'firmware/components/csos_core/ui_automation.cpp'),
                 str(root/'firmware/components/csos_device/ui_automation_device.cpp'),'-o',str(exe)]
        subprocess.run(args,env=env,check=True)
        for mode in ('normal','physical','physical-held'):subprocess.run([str(exe),mode],env=env,check=True,timeout=10)
        off=[compiler,'-std=c++17','-Wall','-Wextra','-Werror','-DCONFIG_CSOS_UI_AUTOMATION=0',
             '-I',str(root/'tests/native_transport/idf'),'-I',str(root/'firmware/components/csos_device/include'),
             '-I',str(root/'firmware/components/csos_core/include'),str(root/'tests/native_ui_automation/off_test.cpp'),
             str(root/'firmware/components/csos_device/ui_automation_device.cpp'),'-o',str(exe)]
        subprocess.run(off,env=env,check=True);subprocess.run([str(exe)],env=env,check=True,timeout=10)
        print('PASS default-Off diagnostic input has no SDK implementation dependency')

if __name__=='__main__':main()
