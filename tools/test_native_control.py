"""Replay production native control with simulated SDK I/O and real pinned cJSON."""

import os
import shutil
import subprocess
import tempfile
from pathlib import Path


def main():
    root = Path(__file__).resolve().parents[1]
    cxx = os.environ.get("CXX") or shutil.which("g++")
    if not cxx:
        raise SystemExit("Set CXX to a C++17 host compiler.")
    env = os.environ.copy()
    env["PATH"] = str(Path(cxx).parent) + os.pathsep + env["PATH"]
    cc = (
        os.environ.get("CC")
        or shutil.which("gcc", path=env["PATH"])
        or shutil.which("clang", path=env["PATH"])
    )
    if not cc:
        raise SystemExit("A C compiler is required for pinned cJSON; set CC.")
    core = root / "firmware/components/csos_core"
    device = root / "firmware/components/csos_device"
    json = root / ".tools/idf544/components/json/cJSON"
    if not (json / "cJSON.c").is_file():
        raise SystemExit(
            "Pinned SDK cJSON is missing; prepare the SDK checkout as described in docs/DEVELOPMENT.md."
        )
    parent = root / ".local/tests"
    parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=parent) as directory:
        cjson = Path(directory) / "cjson.o"
        executable = Path(directory) / ("control.exe" if os.name == "nt" else "control")
        subprocess.run(
            [
                cc,
                "-std=c99",
                "-DCJSON_NESTING_LIMIT=32",
                "-c",
                str(json / "cJSON.c"),
                "-o",
                str(cjson),
            ],
            check=True,
            env=env,
        )
        subprocess.run(
            [
                cxx,
                "-std=c++17",
                "-Wall",
                "-Wextra",
                "-Werror",
                "-DCJSON_NESTING_LIMIT=32",
                "-I",
                str(root / "tests/native_control/idf"),
                "-I",
                str(core / "include"),
                "-I",
                str(device / "include"),
                "-I",
                str(json),
                "-I",
                str(root / "tests/native_resources/idf"),
                str(root / "tests/native_control/control_test.cpp"),
                str(device / "control_worker.cpp"),
                str(device / "tls_clock.cpp"),
                str(device / "nothrow_allocation.cpp"),
                *map(str, sorted(core.glob("*.cpp"))),
                str(cjson),
                "-Wl,--wrap=malloc",
                "-o",
                str(executable),
            ],
            check=True,
            env=env,
        )
        subprocess.run([str(executable)], check=True, env=env)
        subprocess.run([str(executable), "probe"], check=True, env=env)


if __name__ == "__main__":
    main()
