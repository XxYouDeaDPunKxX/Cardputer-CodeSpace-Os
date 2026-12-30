"""Check every AUD6 byte using actual pinned SDK CRC and independent struct/zlib."""
import os
from pathlib import Path
import shutil
import struct
import subprocess
import tempfile
import zlib
from test_native_trace import compile_crc


def main():
    root = Path(__file__).resolve().parents[1]
    cxx = os.environ.get("CXX") or shutil.which("g++")
    if not cxx:
        raise SystemExit("Set CXX to a C++17 host compiler.")
    env = os.environ.copy()
    env["PATH"] = str(Path(cxx).parent) + os.pathsep + env["PATH"]
    cc = os.environ.get("CC") or shutil.which("gcc", path=env["PATH"])
    if not cc:
        raise SystemExit("Set CC for the actual SDK CRC replay.")
    core = root / "firmware/components/csos_core"
    device = root / "firmware/components/csos_device"
    parent = root / ".local/tests"
    parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=parent) as directory:
        build = Path(directory)
        crc = compile_crc(root, build, cc, env)
        executable = build / ("microphone-trace.exe" if os.name == "nt" else "microphone-trace")
        subprocess.run([cxx, "-std=c++17", "-Wall", "-Wextra", "-Werror",
                        "-I", str(root / "tests/native_trace/idf"),
                        "-I", str(root / ".tools/idf544/components/esp_rom/include"), "-I", str(core / "include"),
                        str(root / "tests/native_microphone_trace/packet_test.cpp"),
                        str(core / "microphone_trace.cpp"), str(crc), "-o", str(executable)], check=True, env=env)
        capture = build / "packets.bin"
        subprocess.run([str(executable), str(capture)], check=True, env=env)
        data = capture.read_bytes()
        if len(data) != 12 * 548:
            raise SystemExit("Unexpected AUD6 capture length.")
        for fixture in range(12):
            n = 0xffffffff if fixture == 11 else fixture * 0x01020304
            header = struct.pack("<4s5I2H4B", b"AUD6", n, n ^ 0x1234abcd,
                                 (n + 3) & 0xffffffff, (n + 7) & 0xffffffff, (n + 11) & 0xffffffff,
                                 128, 0, fixture, fixture + 1, fixture % 11, 0)
            raw = struct.pack("<128H", *((i * 2 * 257 + fixture * 4093) & 65535 for i in range(128)))
            reference = struct.pack("<128H", *((65535 - i * 2 * 251 + fixture * 73) & 65535 for i in range(128)))
            expected = header + raw + reference
            expected += struct.pack("<I", zlib.crc32(expected))
            if data[fixture * 548:(fixture + 1) * 548] != expected:
                raise SystemExit(f"AUD6 packet fixture {fixture} differs from independent source layout/CRC.")
        for enabled in (0, 1):
            replay = build / ("capture.exe" if os.name == "nt" else "capture")
            case = "capture_test.cpp" if enabled else "off_test.cpp"
            args = [cxx, "-std=c++17", "-pthread", "-Wall", "-Wextra", "-Werror",
                    f"-DCONFIG_CSOS_MICROPHONE_TRACE={enabled}"]
            for path in ("tests/native_microphone_trace/idf", "tests/native_media/idf",
                         "tests/native_trace/idf", "tests/native_transport", "tests/native_transport/idf",
                         "firmware/components/csos_device/include", "firmware/components/csos_core/include",
                         ".tools/idf544/components/esp_rom/include"):
                args += ["-I", str(root / path)]
            args += [str(root / "tests/native_microphone_trace" / case),
                     str(device / "diagnostic_usb_console.cpp"),
                     str(device / "microphone_trace_device.cpp"), str(core / "microphone_trace.cpp"),
                     str(crc), "-o", str(replay)]
            subprocess.run(args, check=True, env=env)
            for mode in (("normal", "foreign", "install-failure") if enabled else ("off",)):
                subprocess.run([str(replay), mode], check=True, env=env, timeout=10)
    print("PASS source AUD6: 12 exact whole packets, pinned SDK CRC, independent struct/zlib and uint32 extremes")


if __name__ == "__main__":
    main()
