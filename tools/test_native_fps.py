"""Replay the production opt-in adapter with only trace/clock hardware replaced."""
import os
from pathlib import Path
import shutil
import subprocess
import tempfile


def main():
    root = Path(__file__).resolve().parents[1]
    compiler = os.environ.get("CXX") or shutil.which("g++") or shutil.which("clang++")
    if not compiler:
        raise SystemExit("Set CXX to a C++17 host compiler.")
    environment = os.environ.copy()
    environment["PATH"] = str(Path(compiler).parent) + os.pathsep + environment["PATH"]
    temporary = root / ".local/tests"
    temporary.mkdir(parents=True, exist_ok=True)
    core = root / "firmware/components/csos_core"
    device = root / "firmware/components/csos_device"
    with tempfile.TemporaryDirectory(dir=temporary) as directory:
        for enabled in (0, 1):
            executable = Path(directory) / ("fps.exe" if os.name == "nt" else "fps")
            subprocess.run([compiler, "-std=c++17", "-Wall", "-Wextra", "-Werror",
                            f"-DCONFIG_CSOS_FPS_PROBE={enabled}",
                            "-I", str(root / "tests/native_fps/idf"),
                            "-I", str(core / "include"), "-I", str(device / "include"),
                            str(root / "tests/native_fps/fps_test.cpp"),
                            str(device / "fps_probe_device.cpp"), str(core / "fps_probe.cpp"),
                            "-o", str(executable)], check=True, env=environment)
            subprocess.run([str(executable)], check=True, env=environment)


if __name__ == "__main__":
    main()
