"""Opt-in real Linux filesystem/venv qualification, without starting services.

Run only in an isolated evidence checkout. It never uses the old product state,
management credentials, desktop/profile defaults or existing service ports.
"""
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

from csos_host.provision import load_state,provision
from csos_host.runtime_install import check,environment_python


def main():
    root=Path(__file__).resolve().parents[1]
    base=shutil.which('python3.12')
    if not base:raise RuntimeError('The qualified Linux Python3.12 bootstrap is required')
    with tempfile.TemporaryDirectory(prefix='csos-runtime-') as temporary:
        state=Path(temporary)/'state'
        env=os.environ.copy();env['PYTHONPATH']=str(root/'host');env['PYTHONDONTWRITEBYTECODE']='1'
        command=[base,'-B','-m','csos_host.runtime_install']
        def action(name,expected=0):
            run=subprocess.run([*command,name,'--source',str(root),'--state',str(state)],
                               env=env,capture_output=True,text=True,timeout=240)
            if run.returncode!=expected:
                # Only the production CLI's sanitized message, never inherited
                # environment or captured pip resolver output.
                raise RuntimeError('Runtime '+name+' exit '+str(run.returncode)+': '+run.stderr[-512:])
            return run
        action('install')
        release=check(root,state)
        python=environment_python(release)
        stamp=(release/'venv/pyvenv.cfg').stat().st_mtime_ns
        action('install');action('check')
        assert (release/'venv/pyvenv.cfg').stat().st_mtime_ns==stamp
        env['PYTHONPATH']=str(release/'host')
        loaded=subprocess.check_output([str(python),'-B','-c',
            'import csos_host;print(csos_host.__file__)'],env=env,text=True).strip()
        assert Path(loaded)==release/'host/csos_host/__init__.py'
        fixture={'CSOS_BRIDGE_USER':'fixture-user','CSOS_BRIDGE_PASSWORD':'fixture-basic',
                 'CSOS_CXL_PIN':'fixture-pin','CSOS_GH_TOKEN':'fixture-management',
                 'CSOS_GH_TOKEN_EXPIRES':'2026-12-03','CODESPACE_NAME':'fixture-space'}
        assert provision(state,fixture)
        assert state.stat().st_mode&0o777==0o700
        for name in ('bridge.json','desktop.json','github.json','exposure.json'):
            assert (state/name).stat().st_mode&0o777==0o600
        desktop=state/'desktop.json'
        values=json.loads(desktop.read_text());values.update(fps=17,stretch=False)
        desktop.write_text(json.dumps(values))
        before={p.name:p.read_bytes() for p in (state/name for name in
                ('bridge.json','desktop.json','github.json','exposure.json'))}
        assert provision(state,{})
        assert all((state/name).read_bytes()==data for name,data in before.items())
        assert not load_state(state).exposure['enabled']
        subprocess.run([str(python),'-B','-c',
            'import sys;from csos_host.provision import load_state;s=load_state(sys.argv[1]);'
            'assert s.desktop.fps==17 and not s.exposure["enabled"];print("Snapshot config consumed")',str(state)],
            env=env,check=True,timeout=15)
        (state/'supervisord.pid').write_text(str(os.getpid()))
        pointer=(state/'active-release.json').read_bytes()
        action('install',expected=1)
        assert (state/'active-release.json').read_bytes()==pointer
        (state/'supervisord.pid').unlink()
        action('check')
        marker=json.loads((release/'environment.json').read_text())
        assert len(marker['pins'])==18
        print(json.dumps({'actual_venv_install':True,'exact_dependencies':18,'runtime':release.name,
                          'snapshot_executed':True,'repeat_without_rebuild':True,'private_modes':True,
                          'source_roles_preserved':True,'supervisor_guard':True,'services_started':False}))


if __name__=='__main__':main()
