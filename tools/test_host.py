"""Run actual host-library checks in the isolated pinned production environment."""
import os
from pathlib import Path
import subprocess


def host_python(root):
    default = root / ".tools/host-python" / ("Scripts/python.exe" if os.name=="nt" else "bin/python")
    python = Path(os.environ.get("CSOS_HOST_PYTHON",default))
    if not python.is_file():
        raise SystemExit("Prepare .tools/host-python using host/requirements.lock; see docs/DEVELOPMENT.md.")
    return python


def verify_versions(root, python):
    verify = ("import importlib.metadata as m,sys; from pathlib import Path; "
              "pins=[line.split('==') for line in Path(sys.argv[1]).read_text().splitlines() if line and not line.startswith('#')]; "
              "assert all(m.version(name)==version for name,version in pins), 'Host dependency pin mismatch'; "
              "print('Host dependency versions verified.')")
    subprocess.run([str(python),"-B","-c",verify,str(root / "host/requirements.lock")],check=True)


def main():
    root = Path(__file__).resolve().parents[1]
    python = host_python(root); verify_versions(root,python)
    env = os.environ.copy(); env["PYTHONPATH"] = str(root / "host")
    subprocess.run([str(python),"-B","-m","unittest","discover","-s",str(root / "tests/host"),"-p","*_test.py"],
                   check=True,env=env)
    subprocess.run(["node","--test",str(root / "tests/host/presence_rpc_test.cjs")],check=True)


if __name__ == "__main__":
    main()
