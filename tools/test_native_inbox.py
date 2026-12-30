"""Replay production receiver and native SDK image handoff with simulated I/O."""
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
        executable = Path(directory) / ("inbox.exe" if os.name == "nt" else "inbox")
        for enabled, episodes, telemetry in ((0,0,0),(1,0,0),(0,1,0),(1,1,0),(0,0,1),(1,0,1),(0,1,1),(1,1,1)):
            subprocess.run([cxx,"-std=c++17","-Wall","-Wextra","-Werror",f"-DCONFIG_CSOS_FRAME_TRACE={enabled}",f"-DCONFIG_CSOS_RX_EPISODES={episodes}",f"-DCONFIG_CSOS_MEDIA_TELEMETRY={telemetry}",
                            "-I",str(root / "tests/native_inbox/idf"),"-I",str(core / "include"),"-I",str(device / "include"),
                            str(root / "tests/native_inbox/inbox_test.cpp"),str(device / "desktop_inbox.cpp"),
                            str(core / "desktop_receiver.cpp"),str(core / "desktop_protocol.cpp"),
                            "-o",str(executable)],check=True,env=env)
            subprocess.run([str(executable)],check=True,env=env)


if __name__ == "__main__":
    main()
