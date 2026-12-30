"""Source0592cf7 managed XFCE defaults, preserved ordinary starts and restore."""
import argparse
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile

_OWNER={'version':1,'profile':'cardputer-codespace-os'}


def _identity(path):
    value=json.loads(path.read_text(encoding='utf-8'))
    if not isinstance(value,dict) or type(value.get('version')) is not int or value!=_OWNER:
        raise ValueError('Invalid desktop profile state')


def _atomic_text(path,text):
    path.parent.mkdir(parents=True,exist_ok=True)
    fd,temporary=tempfile.mkstemp(prefix='.profile-',dir=path.parent)
    try:
        with os.fdopen(fd,'w',encoding='utf-8',newline='\n') as stream:
            stream.write(text);stream.flush();os.fsync(stream.fileno())
        os.replace(temporary,path)
        if path.read_text(encoding='utf-8')!=text:raise OSError('Desktop profile write verification failed')
    finally:Path(temporary).unlink(missing_ok=True)


def _assets(directory):
    data=json.loads((directory/'profile.json').read_text(encoding='utf-8'))
    fields={'version','theme','base_theme','scrollbar_px','gtk_overlay_scrolling',
            'xsettings','xfwm4','desktop','panel','plugins','launchers'}
    if (not isinstance(data,dict) or set(data)!=fields or type(data['version']) is not int or data['version']!=1 or
            type(data['scrollbar_px']) is not int or data['scrollbar_px']<=0 or type(data['gtk_overlay_scrolling']) is not bool):
        raise ValueError('Invalid version1 desktop profile')
    def name(value):
        if not isinstance(value,str) or not re.fullmatch('[A-Za-z0-9_-]+',value):
            raise ValueError('Invalid managed desktop asset name')
    name(data['theme']);name(data['base_theme'])
    def properties(values):
        if not isinstance(values,dict) or any(not isinstance(key,str) or not key or
                type(value) not in (str,int,bool) for key,value in values.items()):
            raise ValueError('Invalid managed desktop properties')
    for channel in ('xsettings','xfwm4','desktop','panel'):properties(data[channel])
    if not isinstance(data['plugins'],list) or not data['plugins']:raise ValueError('Missing panel plugins')
    for plugin in data['plugins']:
        if not isinstance(plugin,dict) or set(plugin)-{'name','settings'} or 'name' not in plugin:
            raise ValueError('Invalid managed panel plugin')
        name(plugin['name']);properties(plugin.get('settings',{}))
    if not isinstance(data['launchers'],list) or not data['launchers']:raise ValueError('Missing launchers')
    launchers={}
    for item in data['launchers']:
        name(item)
        if item in launchers:raise ValueError('Duplicate managed launcher')
        launchers[item]=(directory/'launchers'/(item+'.desktop')).read_text(encoding='utf-8')
    css=(directory/'CSOS-Greybird/gtk-3.0/gtk.css').read_text(encoding='utf-8')
    css=css.replace('@BASE_THEME@',data['base_theme']).replace('@SCROLLBAR_PX@',str(data['scrollbar_px']))
    return data,css,launchers


def _set(channel,name,kind,*values,array=False):
    command=['xfconf-query','-c',channel,'-p',name,'--create']
    if array:command.append('--force-array')
    for value in values:
        command.extend(('-t',kind,'-s',str(value).lower() if kind=='bool' else str(value)))
    subprocess.run(command,check=True)


def _kind(value,numeric):return 'bool' if type(value) is bool else numeric if type(value) is int else 'string'


def apply(assets,home,config,*,restore=False):
    assets,home,config=Path(assets),Path(home),Path(config)
    settings=config/'cardputer-codespace-os'
    marker=settings/'desktop-profile.json';pending=settings/'desktop-profile-pending.json'
    if marker.exists() and not restore:
        _identity(marker)
        if pending.exists():raise RuntimeError('Desktop profile restore is incomplete; retry explicit restore')
        return False
    data,css,launchers=_assets(assets)  # Validate/read everything before mutation.
    identity=json.dumps(_OWNER,separators=(',',':'))+'\n'
    _atomic_text(pending,identity)
    theme=home/'.themes'/data['theme']
    _atomic_text(theme/'gtk-3.0/gtk.css',css)
    gtk2=theme/'gtk-2.0'
    if not gtk2.exists() and not gtk2.is_symlink():
        gtk2.symlink_to(Path('/usr/share/themes')/data['base_theme']/'gtk-2.0',target_is_directory=True)
    for channel,values in (('xsettings',{'/Net/ThemeName':data['theme'],**data['xsettings']}),
                           ('xfwm4',data['xfwm4']),('xfce4-desktop',data['desktop'])):
        for key,value in values.items():_set(channel,key,_kind(value,'int'),value)
    for key,value in data['panel'].items():_set('xfce4-panel','/panels/panel-1/'+key,_kind(value,'uint'),value)
    ids=[]
    for identifier,plugin in enumerate(data['plugins'],start=101):
        ids.append(identifier);key='/plugins/plugin-'+str(identifier);name=plugin['name']
        _set('xfce4-panel',key,'string',name)
        for prop,value in plugin.get('settings',{}).items():
            _set('xfce4-panel',key+'/'+prop,_kind(value,'uint'),value)
        if name=='directorymenu':_set('xfce4-panel',key+'/base-directory','string',home)
        if name=='launcher':
            target=config/'xfce4/panel'/('launcher-'+str(identifier))
            for item,text in launchers.items():_atomic_text(target/(item+'.desktop'),text)
            _set('xfce4-panel',key+'/items','string',*(item+'.desktop' for item in launchers),array=True)
    _set('xfce4-panel','/panels/panel-1/plugin-ids','int',*ids,array=True)
    _set('xfce4-panel','/panels','int',1,array=True)
    _atomic_text(settings/'gtk-overlay-scrolling',str(int(data['gtk_overlay_scrolling']))+'\n')
    _atomic_text(marker,identity);_identity(marker)
    pending.unlink()
    return True


def main(argv=None):
    parser=argparse.ArgumentParser(description='Initialize or explicitly restore the managed CS OS desktop profile')
    parser.add_argument('--restore',action='store_true',help='Reapply the source managed defaults')
    parser.add_argument('--assets',type=Path,default=Path(__file__).resolve().parents[2]/'desktop')
    args=parser.parse_args(argv)
    if sys.platform!='linux':
        print('The desktop profile requires Linux/XFCE.',file=sys.stderr);return 2
    home=Path.home();configured=Path(os.environ.get('XDG_CONFIG_HOME',''))
    config=configured if configured.is_absolute() else home/'.config'
    try:apply(args.assets,home,config,restore=args.restore)
    except (OSError,ValueError,RuntimeError,subprocess.SubprocessError):
        print('Desktop profile application failed or a previous restore is incomplete.',file=sys.stderr);return 1
    return 0


if __name__=='__main__':raise SystemExit(main())
