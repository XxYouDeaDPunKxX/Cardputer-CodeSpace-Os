"""Replay the unchanged production native station adapter with simulated IDF I/O."""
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
    temporary = root / ".local/tests"
    temporary.mkdir(parents=True, exist_ok=True)
    environment = os.environ.copy()
    environment["PATH"] = str(Path(compiler).parent) + os.pathsep + environment["PATH"]
    core = root / "firmware/components/csos_core"
    device = root / "firmware/components/csos_device"
    with tempfile.TemporaryDirectory(dir=temporary) as directory:
        executable = Path(directory) / ("station.exe" if os.name == "nt" else "station")
        subprocess.run([compiler, "-std=c++17", "-Wall", "-Wextra", "-Werror",
                        "-I", str(root / "tests/native_station/idf"), "-I", str(core / "include"),
                        "-I", str(device / "include"), str(root / "tests/native_station/station_test.cpp"),
                        str(device / "wifi_station.cpp"), *map(str, sorted(core.glob("*.cpp"))),
                        "-o", str(executable)], check=True, env=environment)
        subprocess.run([str(executable)], check=True, env=environment)


if __name__ == "__main__":
    main()
