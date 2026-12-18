"""Exercise production resource collection, replacing only unavailable SDK I/O."""

import os
import shutil
import subprocess
import tempfile
from pathlib import Path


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
        executable = Path(directory) / ("resources.exe" if os.name == "nt" else "resources")
        subprocess.run(
            [
                compiler,
                "-std=c++17",
                "-Wall",
                "-Wextra",
                "-Werror",
                "-I",
                str(root / "tests/native_resources/idf"),
                "-I",
                str(core / "include"),
                "-I",
                str(device / "include"),
                str(root / "tests/native_resources/resources_test.cpp"),
                str(device / "device_resources.cpp"),
                str(core / "cpu_window.cpp"),
                "-o",
                str(executable),
            ],
            check=True,
            env=environment,
        )
        subprocess.run([str(executable)], check=True, env=environment)
        allocation = Path(directory) / ("nothrow.exe" if os.name == "nt" else "nothrow")
        subprocess.run(
            [
                compiler,
                "-std=c++17",
                "-Wall",
                "-Wextra",
                "-Werror",
                "-I",
                str(root / "tests/native_resources/idf"),
                str(root / "tests/native_resources/nothrow_test.cpp"),
                str(device / "nothrow_allocation.cpp"),
                "-Wl,--wrap=malloc",
                "-o",
                str(allocation),
            ],
            check=True,
            env=environment,
        )
        subprocess.run([str(allocation)], check=True, env=environment)


if __name__ == "__main__":
    main()
