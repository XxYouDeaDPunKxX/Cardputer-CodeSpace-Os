"""Replay optional source aggregate output with only SDK clock/heap/JTAG replaced."""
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
        executable = Path(directory) / ("media-telemetry.exe" if os.name == "nt" else "media-telemetry")
        for enabled, microphone_trace, usb in ((0,0,0),(1,0,0),(0,1,0),(1,1,0),(0,0,1),(1,0,1)):
            subprocess.run([cxx, "-std=c++17", "-Wall", "-Wextra", "-Werror", f"-DCONFIG_CSOS_MEDIA_TELEMETRY={enabled}",
                            f"-DCONFIG_CSOS_MICROPHONE_TRACE={microphone_trace}",
                            f"-DCONFIG_CSOS_USB_HEALTH={usb}",
                            "-I", str(root / "tests/native_media_telemetry/idf"),
                            "-I", str(root / "tests/native_fps/idf"), "-I", str(core / "include"), "-I", str(device / "include"),
                            str(root / "tests/native_media_telemetry/telemetry_test.cpp"),
                            str(device / "media_telemetry_device.cpp"), str(core / "media_telemetry.cpp"),
                            "-o", str(executable)], check=True, env=env)
            subprocess.run([str(executable)], check=True, env=env)


if __name__ == "__main__":
    main()
