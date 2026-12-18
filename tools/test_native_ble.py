"""Replay the native BLE lifetime owner without a controller, radio or service."""

import os
import shutil
import subprocess
import tempfile
from pathlib import Path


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
        includes = [
            'tests/native_ble/idf',
            'firmware/components/csos_ble/include',
            'firmware/components/csos_core/include',
            'firmware/components/csos_device/include',
        ]
        flags = ['-std=c++17', '-O2', '-Wall', '-Wextra', '-Werror']
        for include in includes:
            flags.extend(['-I', str(root / include)])

        def replay(name, sources, modes):
            executable = Path(directory) / (name + ('.exe' if os.name == 'nt' else ''))
            subprocess.run(
                [
                    compiler,
                    *flags,
                    *(str(root / source) for source in sources),
                    '-o',
                    str(executable),
                ],
                check=True,
                env=env,
            )
            for mode in modes:
                subprocess.run([str(executable), *mode], check=True, env=env, timeout=10)

        controller_modes = (
            'cycle',
            'foreign-init',
            'foreign-enabled',
            'init-failure',
            'enable-failure',
            'disable-failure',
            'deinit-failure',
            'init-postcondition',
            'enable-postcondition',
            'deinit-postcondition',
        )
        replay(
            'controller',
            [
                'tests/native_ble/controller_test.cpp',
                'firmware/components/csos_ble/ble_controller.cpp',
            ],
            [(mode,) for mode in controller_modes],
        )
        replay(
            'trial',
            ['tests/native_ble/trial_test.cpp', 'firmware/components/csos_ble/ble_trial.cpp'],
            [()],
        )
        replay(
            'device',
            [
                'tests/native_ble/device_test.cpp',
                'firmware/components/csos_ble/ble_trial_device.cpp',
                'firmware/components/csos_ble/ble_trial.cpp',
                'firmware/components/csos_ble/ble_controller.cpp',
            ],
            [
                (mode,)
                for mode in (
                    'cycle',
                    'queued-stop',
                    'init-stop',
                    'late-init',
                    'task-refusal',
                    'usb-refusal',
                )
            ],
        )
        invalid = subprocess.run(
            [
                compiler,
                '-std=c++17',
                '-DCONFIG_BT_CONTROLLER_ONLY=0',
                '-I',
                str(root / 'tests/native_ble/idf'),
                '-I',
                str(root / 'firmware/components/csos_ble/include'),
                '-fsyntax-only',
                str(root / 'firmware/components/csos_ble/ble_controller.cpp'),
            ],
            capture_output=True,
            text=True,
            env=env,
            check=False,
        )
        if invalid.returncode == 0 or 'Linux-managed BLE requires' not in invalid.stderr:
            raise RuntimeError('The BLE module accepted a configuration with a local host stack.')
        print('PASS native BLE rejects a non-controller-only build')


if __name__ == '__main__':
    main()
