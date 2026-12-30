"""Replay production tracing and the actual pinned SDK CRC; independently check zlib."""
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import zlib


def compile_crc(root, build, cc, environment):
    crc = build / "trace-crc.o"
    subprocess.run([cc, "-std=c17", "-Wall", "-Wextra", "-Werror", "-I", str(root / "tests/native_trace/idf"),
                    "-c", str(root / ".tools/idf544/components/esp_rom/patches/esp_rom_crc.c"),
                    "-o", str(crc)], check=True, env=environment)
    return crc


def main():
    root = Path(__file__).resolve().parents[1]
    compiler = os.environ.get("CXX") or shutil.which("g++")
    if not compiler:
        raise SystemExit("Set CXX to a C++17 host compiler.")
    environment = os.environ.copy()
    environment["PATH"] = str(Path(compiler).parent) + os.pathsep + environment["PATH"]
    cc = os.environ.get("CC") or shutil.which("gcc", path=environment["PATH"])
    if not cc:
        raise SystemExit("Set CC for the actual SDK CRC replay.")
    core, device = root / "firmware/components/csos_core", root / "firmware/components/csos_device"
    sdk = root / ".tools/idf544/components/esp_rom"
    temporary = root / ".local/tests"
    temporary.mkdir(parents=True, exist_ok=True)
    rows = (b"frame_stats,1,1,0,0,0,0,0\n"
            b"tx_stats,2,1,1,0,0,0\n"
            b"audio_stats,2,240,1,1,0,0\n"
            b"frame,4,100,1,2,3,4,0\n"
            b"ack_tx,4,300,1,1\n"
            b"ack_tx,5,500,2,2\n"
            b"audio_hist,80,1\n"
            b"audio_gap,81000,80000\n")
    with tempfile.TemporaryDirectory(dir=temporary) as directory:
        build = Path(directory)
        crc = compile_crc(root, build, cc, environment)
        executable = build / ("trace.exe" if os.name == "nt" else "trace")
        for enabled in (0, 1):
            subprocess.run([compiler, "-std=c++17", "-Wall", "-Wextra", "-Werror",
                            f"-DCONFIG_CSOS_FRAME_TRACE={enabled}",
                            "-I", str(root / "tests/native_trace/idf"), "-I", str(root / "tests/native_fps/idf"),
                            "-I", str(sdk / "include"), "-I", str(core / "include"), "-I", str(device / "include"),
                            str(root / "tests/native_trace/trace_test.cpp"), str(device / "frame_trace_device.cpp"),
                            str(core / "frame_trace.cpp"), str(core / "desktop_protocol.cpp"), str(crc),
                            "-o", str(executable)], check=True, env=environment)
            output = subprocess.check_output([str(executable)], env=environment)
            if not enabled:
                assert output == b"", output
                continue
            footer = f"[CXL-DIAG END count=8 crc32={zlib.crc32(rows):08x} complete=1]\n".encode()
            expected = b"[CXL-DIAG BEGIN v1]\n" + rows + footer
            assert output == expected, (output, expected)
            refused = subprocess.check_output([str(executable), "4"], env=environment)
            assert refused == expected.replace(b"audio_stats,2,240,1,1,0,0\n", b"").replace(b"complete=1]", b"complete=0]"), refused
    print("PASS native optional frame/ACK/audio dump: Off zero I/O; On source rows, SDK CRC/zlib, refusal and count/completeness")


if __name__ == "__main__":
    main()
