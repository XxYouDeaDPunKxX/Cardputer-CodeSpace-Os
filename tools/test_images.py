"""Exercise production image conversion with the actual pinned M5GFX codecs."""

import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
from test_host import host_python, verify_versions


def main():
    root = Path(__file__).resolve().parents[1]
    cxx = os.environ.get("CXX") or shutil.which("g++")
    if not cxx:
        raise SystemExit("Set CXX to a C++17 compiler.")
    env = os.environ.copy()
    env["PATH"] = str(Path(cxx).parent) + os.pathsep + env["PATH"]
    cc = os.environ.get("CC") or shutil.which("gcc", path=env["PATH"])
    if not cc:
        raise SystemExit("Set CC to compile the actual pinned C codecs.")
    ui = root / "firmware/components/csos_ui"
    core = root / "firmware/components/csos_core"
    device = root / "firmware/components/csos_device"
    vendor = root / "firmware/components/M5GFX/src"
    parent = root / ".local/tests"
    parent.mkdir(parents=True, exist_ok=True)
    fixtures = json.loads((root / "tests/images/fixtures.json").read_text(encoding="utf-8"))
    with tempfile.TemporaryDirectory(dir=parent) as directory:
        build = Path(directory)
        header = ["#include <array>", "#include <cstdint>"]
        for name, value in fixtures["data"].items():
            data = bytes.fromhex(value)
            header.append(
                f"constexpr std::array<std::uint8_t,{len(data)}> {name}{{"
                + ",".join(str(byte) for byte in data)
                + "};"
            )
        (build / "image_fixtures.hpp").write_text("\n".join(header), encoding="utf-8")
        objects = []
        for source in ("lgfx_tjpgd.c", "lgfx_miniz.c"):
            target = build / (source + ".o")
            subprocess.run(
                [cc, "-std=c99", "-c", str(vendor / "lgfx/utility" / source), "-o", str(target)],
                check=True,
                env=env,
            )
            objects.append(str(target))
        jpeg_vendor = root / "firmware/components/JPEGDEC/vendor"
        jpeg_object = build / "jpegdec.o"
        subprocess.run(
            [
                cxx,
                "-std=c++17",
                "-O2",
                "-DNO_SIMD=1",
                "-DCSOS_JPEGDEC_CODEC=1",
                "-isystem",
                str(jpeg_vendor),
                "-c",
                str(jpeg_vendor / "JPEGDEC.cpp"),
                "-o",
                str(jpeg_object),
            ],
            check=True,
            env=env,
        )
        objects.append(str(jpeg_object))
        executable = build / ("images.exe" if os.name == "nt" else "images")
        subprocess.run(
            [
                cxx,
                "-std=c++17",
                "-Wall",
                "-Wextra",
                "-Werror",
                "-DNO_SIMD=1",
                "-DCSOS_JPEGDEC_CODEC=1",
                "-isystem",
                str(jpeg_vendor),
                "-I",
                str(core / "include"),
                "-I",
                str(ui / "include"),
                "-I",
                str(vendor),
                "-I",
                str(build),
                str(root / "tests/images/image_test.cpp"),
                str(ui / "desktop_image.cpp"),
                str(core / "desktop_protocol.cpp"),
                *objects,
                "-o",
                str(executable),
            ],
            check=True,
            env=env,
        )
        subprocess.run([str(executable)], check=True, env=env)
        frame_check = build / ("frames.exe" if os.name == "nt" else "frames")
        for enabled in (0, 1):
            subprocess.run(
                [
                    cxx,
                    "-std=c++17",
                    "-Wall",
                    "-Wextra",
                    "-Werror",
                    "-DNO_SIMD=1",
                    "-DCSOS_JPEGDEC_CODEC=1",
                    "-isystem",
                    str(jpeg_vendor),
                    f"-DCONFIG_CSOS_MEDIA_TELEMETRY={enabled}",
                    "-I",
                    str(core / "include"),
                    "-I",
                    str(ui / "include"),
                    "-I",
                    str(vendor),
                    "-I",
                    str(build),
                    str(root / "tests/images/frame_test.cpp"),
                    str(ui / "desktop_image.cpp"),
                    str(ui / "desktop_frame.cpp"),
                    str(core / "desktop_uplink.cpp"),
                    str(core / "external_display.cpp"),
                    str(core / "desktop_protocol.cpp"),
                    *objects,
                    "-o",
                    str(frame_check),
                ],
                check=True,
                env=env,
            )
            subprocess.run([str(frame_check)], check=True, env=env)
        host_check = build / ("host-frame.exe" if os.name == "nt" else "host-frame")
        subprocess.run(
            [
                cxx,
                "-std=c++17",
                "-Wall",
                "-Wextra",
                "-Werror",
                "-DNO_SIMD=1",
                "-DCSOS_JPEGDEC_CODEC=1",
                "-isystem",
                str(jpeg_vendor),
                "-I",
                str(core / "include"),
                "-I",
                str(ui / "include"),
                "-I",
                str(vendor),
                "-I",
                str(device / "include"),
                "-I",
                str(root / "tests/native_transport/idf"),
                "-I",
                str(root / "tests/native_transport"),
                str(root / "tests/images/host_replay.cpp"),
                str(ui / "desktop_image.cpp"),
                str(ui / "desktop_frame.cpp"),
                str(core / "desktop_uplink.cpp"),
                str(core / "desktop_receiver.cpp"),
                str(core / "external_display.cpp"),
                str(core / "desktop_protocol.cpp"),
                str(device / "desktop_inbox.cpp"),
                str(device / "desktop_outbox.cpp"),
                *objects,
                "-o",
                str(host_check),
            ],
            check=True,
            env=env,
        )
        python = host_python(root)
        verify_versions(root, python)
        env["PYTHONPATH"] = str(root / "host")
        subprocess.run(
            [str(python), "-B", str(root / "tests/host/frame_replay.py"), str(host_check)],
            check=True,
            env=env,
        )
        subprocess.run(
            [str(python), "-B", str(root / "tests/host/runtime_frame_replay.py"), str(host_check)],
            check=True,
            env=env,
        )
        subprocess.run(
            [
                str(python),
                "-B",
                str(root / "tests/host/runtime_frame_replay.py"),
                str(host_check),
                "lossless",
            ],
            check=True,
            env=env,
        )
        subprocess.run(
            [
                str(python),
                "-B",
                str(root / "tests/host/runtime_frame_replay.py"),
                str(host_check),
                "regional",
            ],
            check=True,
            env=env,
        )


if __name__ == "__main__":
    main()
