"""Generate private first-install access; Wi-Fi remains a device setup step."""
import argparse
import json
import os
from pathlib import Path
import re
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
LIMITS = {'codespace_name':80, 'github_token':255, 'bridge_user':64,
          'bridge_password':128, 'cxl_pin':64, 'wss_host':127}


def _unique(pairs):
    result = {}
    for key,value in pairs:
        if key in result:raise ValueError('Duplicate private configuration field')
        result[key] = value
    return result


def _read(path):
    data = json.loads(Path(path).read_text(encoding='utf-8-sig'), object_pairs_hook=_unique)
    if not isinstance(data,dict) or set(data) != set(LIMITS):
        raise ValueError('The complete private access configuration is required')
    for key,limit in LIMITS.items():
        value = data[key]
        if (not isinstance(value,str) or not 1 <= len(value) <= limit or
                any(ord(char) < 32 or ord(char) > 126 for char in value)):
            raise ValueError('Invalid private access field')
    name = data['codespace_name']
    if (re.fullmatch(r'[A-Za-z0-9-]+', name) is None or
            data['wss_host'].lower() != name.lower()+'-8089.app.github.dev' or
            ':' in data['bridge_user'] or any(ord(char) <= 32 for char in data['github_token'])):
        raise ValueError('Invalid private endpoint or credential format')
    return data


def _write(path, text):
    path.parent.mkdir(mode=0o700,parents=True,exist_ok=True)
    fd,temporary = tempfile.mkstemp(prefix='.configure-',dir=path.parent)
    try:
        with os.fdopen(fd,'w',encoding='utf-8',newline='\n') as stream:
            stream.write(text);stream.flush();os.fsync(stream.fileno())
        os.replace(temporary,path)
    finally:Path(temporary).unlink(missing_ok=True)


def generate(config, root):
    data = _read(config)  # Validate the complete generation before touching outputs.
    fields = ('codespace_name','github_token','bridge_user','bridge_password','cxl_pin')
    def literal(value):return '"'+''.join('\\x%02x'%ord(char) for char in value)+'"'
    header = ('#pragma once\n#include "csos/access_settings.hpp"\n'
              'namespace csos {\ninline constexpr AccessSettings PrivateAccessPreset{\n'+
              ',\n'.join('    '+literal(data[key]) for key in fields)+'\n};\n}\n')
    root = Path(root)
    _write(root/'firmware/components/csos_device/include/csos/access_preset_private.h',header)
    _write(root/'.local/private-access/sdkconfig.defaults',
           'CONFIG_CSOS_PRIVATE_ACCESS_PRESET=y\nCONFIG_CSOS_WSS_HOST='+json.dumps(data['wss_host'])+'\n')


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--config',type=Path,required=True)
    args = parser.parse_args(argv)
    try:generate(args.config,ROOT)
    except (OSError,ValueError):
        print('Private access configuration is invalid or could not be generated.',file=sys.stderr)
        return 2
    print('Private access header and build defaults generated; credential values suppressed.')
    return 0


if __name__ == '__main__':raise SystemExit(main())
