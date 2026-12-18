"""Record an explicitly selected image with the installed ESP-IDF Monitor."""

import argparse
from datetime import datetime, timezone
import hashlib
from importlib import metadata
import json
import os
from pathlib import Path
import re
import subprocess
import sys


def capture_plan(build, port):
    if not port or port.startswith('-') or '://' in port or any(
        char.isspace() or ord(char) < 32 or ord(char) == 127 for char in port
    ):
        raise ValueError('Specify one local serial port, without whitespace or URL schemes')
    build = Path(build).resolve(strict=True)
    description = json.loads((build / 'project_description.json').read_text(encoding='utf-8'))
    if description.get('target') != 'esp32s3':
        raise ValueError('The selected build must target esp32s3')
    artifacts = {}
    for key in ('app_elf', 'app_bin'):
        value = description.get(key)
        if not isinstance(value, str) or not value:
            raise ValueError(f'Missing build field: {key}')
        path = (build / value).resolve(strict=True)
        if not path.is_relative_to(build) or not path.is_file():
            raise ValueError(f'{key} must be a file inside the selected build')
        artifacts[key] = path
    with artifacts['app_elf'].open('rb') as image:
        if image.read(4) != b'\x7fELF':
            raise ValueError('The selected application is not an ELF file')
    sdk = Path(description['idf_path']).resolve(strict=True)
    compiler = Path(description['c_compiler']).resolve(strict=True)
    if not (sdk / 'tools/idf_tools.py').is_file() or not compiler.is_file():
        raise ValueError('The matching SDK and compiler must still exist')
    if description.get('monitor_toolprefix') != 'xtensa-esp32s3-elf-':
        raise ValueError('Unexpected monitor toolchain prefix')
    try:
        version = metadata.version('esp-idf-monitor')
    except metadata.PackageNotFoundError as error:
        raise ValueError('Run this tool with the selected ESP-IDF Python environment') from error
    hashes = {}
    for key, path in artifacts.items():
        with path.open('rb') as image:
            hashes[key] = hashlib.file_digest(image, 'sha256').hexdigest()
    return {
        'version': 1,
        'port': port,
        'build': str(build),
        'project_name': description.get('project_name'),
        'target': 'esp32s3',
        'idf_path': str(sdk),
        'c_compiler': str(compiler),
        'monitor_version': version,
        'elf_sha256': hashes['app_elf'],
        'bin_sha256': hashes['app_bin'],
        'command': [sys.executable, '-m', 'esp_idf_monitor', '--port', port,
                    '--no-reset', '--timestamps', '--save-log', '--disable-auto-color',
                    '--target', 'esp32s3', '--toolchain-prefix',
                    str(compiler.parent / 'xtensa-esp32s3-elf-'), str(artifacts['app_elf'])],
    }


def sdk_environment(sdk):
    environment = os.environ.copy()
    environment.pop('IDF_PYTHON_ENV_PATH', None)
    environment['IDF_PATH'] = str(sdk)
    exports = subprocess.check_output(
        [sys.executable, str(Path(sdk) / 'tools/idf_tools.py'), 'export', '--format', 'key-value'],
        env=environment, text=True,
    )
    for entry in exports.splitlines():
        match = re.fullmatch(r'([A-Za-z_][A-Za-z0-9_]*)=(.*)', entry)
        if not match:
            raise ValueError('Unexpected ESP-IDF environment export')
        name, value = match.groups()
        if name == 'PATH':
            value = value.replace('%PATH%', environment.get('PATH', '')).replace(
                '${PATH}', environment.get('PATH', '')).replace('$PATH', environment.get('PATH', ''))
        environment[name] = value
    return environment


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--port', required=True)
    parser.add_argument('--build', required=True, type=Path)
    parser.add_argument('--output', type=Path, help='New capture directory; existing paths are refused')
    parser.add_argument('--dry-run', action='store_true', help='Validate and print; no port or directory is opened')
    args = parser.parse_args(argv)
    try:
        plan = capture_plan(args.build, args.port)
        if args.dry_run:
            print(json.dumps(plan, indent=2))
            return 0
        output = (args.output or Path(__file__).resolve().parents[1] / '.local/device-captures' /
                  datetime.now(timezone.utc).strftime('%Y%m%dT%H%M%S.%fZ')).resolve()
        if output.exists():
            raise ValueError('Capture directory already exists; choose a fresh path')
        environment = sdk_environment(Path(plan['idf_path']))
        output.parent.mkdir(parents=True, exist_ok=True)
        output.mkdir(mode=0o700)
        plan['started_utc'] = datetime.now(timezone.utc).isoformat()
        (output / 'capture.json').write_text(json.dumps(plan, indent=2) + '\n', encoding='utf-8')
        print(f'Capture: {output}\nNo automatic startup reset. Exit with Ctrl+]; avoid reset/flash keys.', flush=True)
        code = subprocess.call(plan['command'], cwd=output, env=environment)
        (output / 'result.json').write_text(json.dumps({'exit_code': code}) + '\n', encoding='utf-8')
        return code
    except (OSError, ValueError, KeyError, subprocess.SubprocessError) as error:
        parser.error(str(error))


if __name__ == '__main__':
    sys.exit(main())
