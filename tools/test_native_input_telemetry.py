"""Replay optional source input/status rows through the actual native adapter."""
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
    core, device = root / "firmware/components/csos_core", root / "firmware/components/csos_device"
    parent = root / ".local/tests"
    parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=parent) as directory:
        executable = Path(directory) / ("input-telemetry.exe" if os.name == "nt" else "input-telemetry")
        for enabled in (0, 1):
            subprocess.run([cxx, "-std=c++17", "-Wall", "-Wextra", "-Werror", f"-DCONFIG_CSOS_INPUT_TELEMETRY={enabled}",
                            "-I", str(root / "tests/native_media_telemetry/idf"),
                            "-I", str(root / "tests/native_fps/idf"), "-I", str(core / "include"), "-I", str(device / "include"),
                            str(root / "tests/native_input_telemetry/telemetry_test.cpp"),
                            str(device / "input_telemetry_device.cpp"), str(core / "input_telemetry.cpp"),str(core / "desktop_protocol.cpp"),
                            "-o", str(executable)], check=True, env=env)
            subprocess.run([str(executable)], check=True, env=env)


if __name__ == "__main__":
    main()
