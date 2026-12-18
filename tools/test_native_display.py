"""Replay the unchanged native panel/touch adapter with simulated SDK I/O."""
import os
from pathlib import Path
import shutil
import subprocess
import tempfile


def main():
    root = Path(__file__).resolve().parents[1]
    cxx = os.environ.get("CXX") or shutil.which("g++")
    if not cxx:
        raise SystemExit("Set CXX to a C++17 host compiler.")
    env = os.environ.copy()
    env["PATH"] = str(Path(cxx).parent) + os.pathsep + env["PATH"]
    core = root / "firmware/components/csos_core"
    device = root / "firmware/components/csos_device"
    parent = root / ".local/tests"
    parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=parent) as directory:
        executable = Path(directory) / ("display.exe" if os.name == "nt" else "display")
        subprocess.run([cxx,"-std=c++17","-Wall","-Wextra","-Werror",
                        "-I",str(root / "tests/native_display/idf"),"-I",str(core / "include"),"-I",str(device / "include"),
                        str(root / "tests/native_display/display_test.cpp"),str(device / "external_display_port.cpp"),
                        str(core / "external_display.cpp"),"-o",str(executable)],check=True,env=env)
        subprocess.run([str(executable)],check=True,env=env)


if __name__ == "__main__":
    main()
