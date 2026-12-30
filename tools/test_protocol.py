"""Check paired binary codecs and actual SDK HMAC against shared literal fixtures."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile


def write_fixtures(root, build):
    fixture = json.loads((root / "tests/protocol/handshake.json").read_text(encoding="utf-8"))
    fixture["rfc_mac"] = "b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7"
    header = ["#include <array>", "#include <cstdint>"]
    for name, value in fixture.items():
        if name == "pin":
            continue
        data = bytes.fromhex(value)
        header.append(f"constexpr std::array<std::uint8_t,{len(data)}> {name}{{" +
                      ",".join(str(byte) for byte in data) + "};")
    (build / "protocol_fixture.hpp").write_text("\n".join(header), encoding="utf-8")
    records = json.loads((root / "tests/protocol/records.json").read_text(encoding="utf-8"))
    header = ["#include <array>", "#include <vector>", "#include <cstdint>", "namespace csos_test {",
              "struct RecordFixture { bool fromHost; std::uint8_t kind; std::array<std::uint8_t,8> header; std::vector<std::uint8_t> payload; };",
              f"const std::array<RecordFixture,{len(records)}> records{{{{"]
    for row in records:
        head = ",".join(str(byte) for byte in bytes.fromhex(row["header"]))
        body = ",".join(str(byte) for byte in bytes.fromhex(row["payload"]))
        header.append("{" + f"{'true' if row['direction']=='host' else 'false'},{ord(row['kind'])},{{{head}}},{{{body}}}" + "},")
    header.extend(["}};", "}"])
    (build / "desktop_record_fixtures.hpp").write_text("\n".join(header), encoding="utf-8")


def compile_hmac(root, build, cc, env):
    tls = root / ".tools/idf544/components/mbedtls/mbedtls"
    includes = ["-I", str(tls / "include"), "-I", str(root / "tests/protocol"),
                '-DMBEDTLS_CONFIG_FILE="csos_protocol_test_config.h"']
    objects = []
    for source in ("md.c", "sha256.c", "platform_util.c", "platform.c"):
        obj = build / (source + ".o")
        subprocess.run([cc, "-std=c99", *includes, "-c", str(tls / "library" / source),
                        "-o", str(obj)], check=True, env=env)
        objects.append(str(obj))
    return includes, objects


def main():
    root = Path(__file__).resolve().parents[1]
    cxx = os.environ.get("CXX") or shutil.which("g++")
    if not cxx:
        raise SystemExit("Set CXX to a C++17 compiler.")
    env = os.environ.copy()
    env["PATH"] = str(Path(cxx).parent) + os.pathsep + env["PATH"]
    env["PYTHONPATH"] = str(root / "host")
    cc = os.environ.get("CC") or shutil.which("gcc", path=env["PATH"])
    if not cc:
        raise SystemExit("Set CC to a C compiler for the pinned SDK mbedTLS sources.")
    tls = root / ".tools/idf544/components/mbedtls/mbedtls"
    if not (tls / "library/md.c").is_file():
        raise SystemExit("Prepare the pinned SDK and submodules; see docs/DEVELOPMENT.md.")
    tests = root / "tests/protocol"
    parent = root / ".local/tests"
    parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=parent) as directory:
        build = Path(directory)
        write_fixtures(root, build)
        includes, objects = compile_hmac(root, build, cc, env)
        core = root / "firmware/components/csos_core"
        device = root / "firmware/components/csos_device"
        executable = build / ("protocol.exe" if os.name == "nt" else "protocol")
        subprocess.run([cxx, "-std=c++17", "-Wall", "-Wextra", "-Werror", *includes,
                        "-I", str(core / "include"), "-I", str(device / "include"), "-I", str(build),
                        str(tests / "handshake_test.cpp"), str(core / "desktop_protocol.cpp"),
                        str(device / "desktop_auth.cpp"), *objects, "-o", str(executable)], check=True, env=env)
        subprocess.run([str(executable)], check=True, env=env)
        record_check = build / ("records.exe" if os.name == "nt" else "records")
        subprocess.run([cxx,"-std=c++17","-Wall","-Wextra","-Werror",
                        "-I",str(core / "include"),"-I",str(build),str(tests / "records_test.cpp"),
                        str(core / "desktop_protocol.cpp"),"-o",str(record_check)],check=True,env=env)
        subprocess.run([str(record_check)],check=True,env=env)
        env["CSOS_PROTOCOL_REPLAY"] = str(executable)
        subprocess.run([sys.executable, "-B", "-m", "unittest", "discover", "-s", str(tests),
                        "-p", "*_test.py"], check=True, env=env)


if __name__ == "__main__":
    main()
