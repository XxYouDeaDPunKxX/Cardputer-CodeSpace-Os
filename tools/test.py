"""Run production core/native-adapter checks without hardware or live services."""

import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path


def main():
    root = Path(__file__).resolve().parents[1]
    compiler = os.environ.get("CXX") or shutil.which("g++") or shutil.which("clang++")
    if not compiler:
        raise SystemExit("A C++17 compiler is required; set CXX to its executable.")
    core = root / "firmware/components/csos_core"
    tests = sorted((root / "tests/core").glob("*_test.cpp"))
    if not tests:
        raise SystemExit("No core behavior tests were found.")
    temporary = root / ".local/tests"
    temporary.mkdir(parents=True, exist_ok=True)
    environment = os.environ.copy()
    environment["PATH"] = str(Path(compiler).parent) + os.pathsep + environment["PATH"]
    with tempfile.TemporaryDirectory(dir=temporary) as directory:
        workspace = Path(directory).resolve()
        sources = sorted(core.glob("*.cpp"))
        flags = ["-std=c++17", "-Wall", "-Wextra", "-Werror", "-I", str(core / "include")]
        # Every core test uses the same translation units and flags. Compile
        # them once, but link every object into every independently run test.
        objects = []
        for source in sources:
            object_file = workspace / (source.stem + ".o")
            subprocess.run(
                [compiler, *flags, "-c", str(source), "-o", str(object_file)],
                check=True,
                env=environment,
            )
            objects.append(object_file)
        for test in tests:
            executable = workspace / (test.stem + (".exe" if os.name == "nt" else ""))
            subprocess.run(
                [
                    compiler,
                    *flags,
                    str(test),
                    *map(str, objects),
                    "-o",
                    str(executable),
                ],
                check=True,
                env=environment,
            )
            subprocess.run([str(executable)], check=True, env=environment)
    environment["CXX"] = compiler
    subprocess.run(
        [sys.executable, "-B", str(root / "tools/test_native_storage.py")],
        check=True,
        env=environment,
    )
    subprocess.run(
        [sys.executable, "-B", str(root / "tools/test_native_resources.py")],
        check=True,
        env=environment,
    )
    subprocess.run(
        [sys.executable, "-B", str(root / "tools/test_native_fps.py")], check=True, env=environment
    )
    subprocess.run(
        [sys.executable, "-B", str(root / "tools/test_native_trace.py")],
        check=True,
        env=environment,
    )
    subprocess.run(
        [sys.executable, "-B", str(root / "tools/test_native_ui_trace.py")],
        check=True,
        env=environment,
    )
    subprocess.run(
        [sys.executable, "-B", str(root / "tools/test_native_rx_episode.py")],
        check=True,
        env=environment,
    )
    subprocess.run(
        [sys.executable, "-B", str(root / "tools/test_native_station.py")],
        check=True,
        env=environment,
    )
    subprocess.run(
        [sys.executable, "-B", str(root / "tools/test_native_control.py")],
        check=True,
        env=environment,
    )
    subprocess.run(
        [sys.executable, "-B", str(root / "tools/test_native_transport.py")],
        check=True,
        env=environment,
    )
    subprocess.run(
        [sys.executable, "-B", str(root / "tools/test_native_inbox.py")],
        check=True,
        env=environment,
    )
    subprocess.run(
        [sys.executable, "-B", str(root / "tools/test_native_outbox.py")],
        check=True,
        env=environment,
    )
    subprocess.run(
        [sys.executable, "-B", str(root / "tools/test_native_display.py")],
        check=True,
        env=environment,
    )
    subprocess.run(
        [sys.executable, "-B", str(root / "tools/test_native_audio.py")],
        check=True,
        env=environment,
    )
    subprocess.run(
        [sys.executable, "-B", str(root / "tools/test_native_ble.py")],
        check=True,
        env=environment,
    )
    subprocess.run(
        [sys.executable, "-B", str(root / "tools/test_native_media.py")],
        check=True,
        env=environment,
    )
    subprocess.run(
        [sys.executable, "-B", str(root / "tools/test_native_media_telemetry.py")],
        check=True,
        env=environment,
    )
    subprocess.run(
        [sys.executable, "-B", str(root / "tools/test_native_input_telemetry.py")],
        check=True,
        env=environment,
    )
    subprocess.run(
        [sys.executable, "-B", str(root / "tools/test_native_microphone_trace.py")],
        check=True,
        env=environment,
    )
    subprocess.run(
        [sys.executable, "-B", str(root / "tools/test_native_usb_health.py")],
        check=True,
        env=environment,
    )
    subprocess.run(
        [sys.executable, "-B", str(root / "tools/test_native_admission.py")],
        check=True,
        env=environment,
    )
    subprocess.run(
        [sys.executable, "-B", str(root / "tools/test_native_ui_automation.py")],
        check=True,
        env=environment,
    )
    subprocess.run(
        [sys.executable, "-B", str(root / "tools/test_images.py")], check=True, env=environment
    )
    subprocess.run(
        [sys.executable, "-B", str(root / "tools/test_protocol.py")], check=True, env=environment
    )
    subprocess.run(
        [sys.executable, "-B", str(root / "tools/test_host.py")], check=True, env=environment
    )
    subprocess.run(
        [
            sys.executable,
            "-B",
            "-m",
            "unittest",
            "discover",
            "-s",
            str(root / "tests/tools"),
            "-p",
            "*_test.py",
        ],
        check=True,
        env=environment,
    )
    print("All core, native adapter replay and tool checks passed.")


if __name__ == "__main__":
    try:
        main()
    except subprocess.CalledProcessError as error:
        sys.exit(error.returncode if error.returncode > 0 else 1)
