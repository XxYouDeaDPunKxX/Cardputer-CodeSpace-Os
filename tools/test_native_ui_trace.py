"""Exercise the actual optional UI trace adapter with only clock/JTAG replaced."""
import os
from pathlib import Path
import shutil
import subprocess
import tempfile


def main():
    root = Path(__file__).resolve().parents[1]
    compiler = os.environ.get("CXX") or shutil.which("g++")
    if not compiler:
        raise SystemExit("Set CXX to a C++17 host compiler.")
    environment = os.environ.copy()
    environment["PATH"] = str(Path(compiler).parent) + os.pathsep + environment["PATH"]
    core, device = root / "firmware/components/csos_core", root / "firmware/components/csos_device"
    temporary = root / ".local/tests"
    temporary.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=temporary) as directory:
        executable = Path(directory) / ("ui-trace.exe" if os.name == "nt" else "ui-trace")
        for enabled, fps in ((0, 0), (1, 0), (1, 1)):
            subprocess.run([compiler, "-std=c++17", "-Wall", "-Wextra", "-Werror",
                            f"-DCONFIG_CSOS_UI_TRACE={enabled}", f"-DCONFIG_CSOS_FPS_PROBE={fps}",
                            "-I", str(root / "tests/native_fps/idf"),
                            "-I", str(core / "include"), "-I", str(device / "include"),
                            str(root / "tests/native_ui_trace/trace_test.cpp"),
                            str(device / "ui_stall_trace_device.cpp"), str(core / "ui_stall_trace.cpp"),
                            "-o", str(executable)], check=True, env=environment)
            subprocess.run([str(executable)], check=True, env=environment)


if __name__ == "__main__":
    main()
