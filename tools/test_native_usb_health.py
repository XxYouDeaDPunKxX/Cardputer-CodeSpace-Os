"""Replay optional USB health against controlled native USB/stdio/resource seams."""
import os
from pathlib import Path
import shutil
import subprocess
import tempfile


def main():
    root = Path(__file__).resolve().parents[1]
    compiler = os.environ.get('CXX') or shutil.which('g++')
    if not compiler:
        raise SystemExit('Set CXX to a C++17 host compiler.')
    env = os.environ.copy()
    env['PATH'] = str(Path(compiler).parent) + os.pathsep + env['PATH']
    parent = root / '.local/tests'
    parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=parent) as directory:
        for enabled in (0, 1):
            executable = Path(directory) / ('usb-health.exe' if os.name == 'nt' else 'usb-health')
            args = [compiler, '-std=c++17', '-Wall', '-Wextra', '-Werror',
                    f'-DCONFIG_CSOS_USB_HEALTH={enabled}', '-DCONFIG_CSOS_MICROPHONE_TRACE=0']
            for path in ('tests/native_usb_health/idf', 'tests/native_microphone_trace/idf',
                         'tests/native_media/idf', 'tests/native_trace/idf', 'tests/native_transport',
                         'tests/native_transport/idf', 'firmware/components/csos_device/include',
                         'firmware/components/csos_core/include'):
                args += ['-I', str(root / path)]
            args += [str(root / 'tests/native_usb_health' / ('health_test.cpp' if enabled else 'off_test.cpp')),
                     str(root / 'firmware/components/csos_device/diagnostic_usb_console.cpp'),
                     str(root / 'firmware/components/csos_device/usb_health_device.cpp'), '-o', str(executable)]
            subprocess.run(args, check=True, env=env)
            for mode in (('normal', 'wrap', 'foreign', 'install-failure') if enabled else ('off',)):
                subprocess.run([str(executable), mode], check=True, env=env, timeout=10)


if __name__ == '__main__':
    main()
