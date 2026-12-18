"""Fresh source-style Codespaces provisioning; existing operator files win.

Each role is published complete and without replacement. An interrupted group
is not configured until every required role can be read and validated.
"""
import argparse
from dataclasses import dataclass,field
from datetime import date
import json
import os
from pathlib import Path
import stat
import sys
import tempfile

from .bridge import BridgeConfig
from .server import HostConfig

DEFAULT_STATE=Path('/workspaces/.cardputer-codespace-os')
_ROLES=('bridge.json','desktop.json','github.json','exposure.json')
_SECRETS=('CSOS_BRIDGE_USER','CSOS_BRIDGE_PASSWORD','CSOS_CXL_PIN','CSOS_GH_TOKEN')
_EXPOSURE_LIMIT=4096  # Same byte limit as the independent source Node consumer.


@dataclass(frozen=True)
class OperationalState:
    bridge: BridgeConfig=field(repr=False)
    desktop: HostConfig=field(repr=False)
    github_token: str=field(repr=False)
    exposure: dict=field(repr=False)


def _text(value,required=True):
    if (not isinstance(value,str) or (required and not value) or
            not value.isascii() or any(ord(char)<32 or ord(char)==127 for char in value)):
        raise ValueError('Invalid operational configuration text')


def validate_role(name,data):
    if name not in _ROLES:
        raise ValueError('Unknown operational configuration role')
    if not isinstance(data,dict) or type(data.get('version')) is not int or data['version']!=1:
        raise ValueError('A fresh version1 operational configuration is required')
    if name=='desktop.json':return HostConfig.from_dict(data)
    if name=='bridge.json':
        if set(data)!={'version','username','password'}:raise ValueError('Invalid bridge fields')
        return BridgeConfig(data['username'],data['password'])
    if name=='github.json':
        if set(data)!={'version','token'}:raise ValueError('Invalid management fields')
        _text(data['token']);return data['token']
    if (set(data)!={'version','enabled','revision','codespace_name','token_expires','token_has_no_expiry'} or
            type(data['enabled']) is not bool or type(data['token_has_no_expiry']) is not bool):
        raise ValueError('Invalid exposure fields')
    _text(data['revision']);_text(data['codespace_name'],required=False)
    expiry=data['token_expires']
    if expiry is None:
        if not data['token_has_no_expiry']:raise ValueError('Explicit credential expiry is required')
    else:
        if (not isinstance(expiry,str) or data['token_has_no_expiry'] or
                len(expiry)!=10 or date.fromisoformat(expiry).isoformat()!=expiry):
            raise ValueError('Invalid credential expiry')
    if len((json.dumps(data,separators=(',',':'))+'\n').encode('utf-8'))>_EXPOSURE_LIMIT:
        raise ValueError('Exposure policy exceeds the presence consumer limit')
    return data


def _unique(pairs):
    data={}
    for key,value in pairs:
        if key in data:raise ValueError('Duplicate operational configuration field')
        data[key]=value
    return data


def _private_directory(root):
    info=root.lstat()
    if not stat.S_ISDIR(info.st_mode) or (os.name=='posix' and info.st_mode&0o077):
        raise ValueError('The operational state directory must be private')


def _read(path):
    # lstat also refuses symlinks on platforms without O_NOFOLLOW; Linux open
    # enforces the same rule if the directory entry changes between the calls.
    if not stat.S_ISREG(path.lstat().st_mode):raise ValueError('A private regular configuration file is required')
    fd=os.open(path,os.O_RDONLY|getattr(os,'O_NOFOLLOW',0)|getattr(os,'O_BINARY',0))
    with os.fdopen(fd,'r',encoding='utf-8') as stream:
        info=os.fstat(stream.fileno())
        if not stat.S_ISREG(info.st_mode) or (os.name=='posix' and info.st_mode&0o077):
            raise ValueError('The operational configuration file must be private')
        if path.name=='exposure.json':
            if info.st_size>_EXPOSURE_LIMIT:
                raise ValueError('Exposure policy exceeds the presence consumer limit')
            text=stream.read(_EXPOSURE_LIMIT+1)
            if len(text.encode('utf-8'))>_EXPOSURE_LIMIT:
                raise ValueError('Exposure policy exceeds the presence consumer limit')
            data=json.loads(text,object_pairs_hook=_unique)
        else:data=json.load(stream,object_pairs_hook=_unique)
        return validate_role(path.name,data)


def load_role(state,name):
    if name not in _ROLES:
        raise ValueError('Unknown operational configuration role')
    root=Path(state);_private_directory(root)
    return _read(root/name)


def load_state(state):
    root=Path(state);_private_directory(root)
    return OperationalState(*(_read(root/name) for name in _ROLES))


def _publish(path,data):
    fd,temporary=tempfile.mkstemp(prefix='.provision-',dir=path.parent)
    temporary=Path(temporary)
    try:
        with os.fdopen(fd,'w',encoding='utf-8',newline='\n') as stream:
            json.dump(data,stream,separators=(',',':'));stream.write('\n')
            stream.flush();os.fsync(stream.fileno())
        try:os.link(temporary,path)
        except FileExistsError:pass  # Another valid writer/operator wins.
        _read(path)
    finally:temporary.unlink(missing_ok=True)


def provision(state,environ):
    root=Path(state)
    if root.exists() or root.is_symlink():_private_directory(root)
    missing=[]
    for name in _ROLES:
        try:_read(root/name)
        except FileNotFoundError:missing.append(name)
    if not missing:return True
    if not all(environ.get(key) for key in _SECRETS):return False
    expiry=environ.get('CSOS_GH_TOKEN_EXPIRES','') or None
    no_expiry=environ.get('CSOS_GH_TOKEN_NO_EXPIRY')=='1'
    data={
        'bridge.json':{'version':1,'username':environ['CSOS_BRIDGE_USER'],'password':environ['CSOS_BRIDGE_PASSWORD']},
        'desktop.json':{'version':1,'display':':77','desktop_pin':environ['CSOS_CXL_PIN']},
        'github.json':{'version':1,'token':environ['CSOS_GH_TOKEN']},
        'exposure.json':{'version':1,'enabled':environ.get('CSOS_EXPOSE_PUBLIC')=='1','revision':'initial-provision',
                         'codespace_name':environ.get('CODESPACE_NAME',''),'token_expires':expiry,
                         'token_has_no_expiry':no_expiry}}
    for name,record in data.items():validate_role(name,record)
    root.mkdir(mode=0o700,parents=True,exist_ok=True);_private_directory(root)
    for name in missing:_publish(root/name,data[name])
    load_state(root)
    return True


def main(argv=None):
    parser=argparse.ArgumentParser(description='Provision fresh CS OS host configuration from Codespaces secrets')
    parser.add_argument('--state',type=Path,default=DEFAULT_STATE)
    args=parser.parse_args(argv)
    try:configured=provision(args.state,os.environ)
    except (OSError,ValueError):
        print('Host configuration is invalid or could not be saved.',file=sys.stderr);return 2
    if not configured:
        print('Host not configured. Supply the four CSOS credentials and explicit management-token expiry.')
    else:print('Host configuration validated. Existing operator files preserved; credential values suppressed.')
    return 0


if __name__=='__main__':raise SystemExit(main())
