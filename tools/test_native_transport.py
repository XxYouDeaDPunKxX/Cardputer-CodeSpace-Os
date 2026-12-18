"""Replay the production WSS adapter against pinned public headers and SDK I/O doubles."""
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
from test_protocol import compile_hmac, write_fixtures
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
        raise SystemExit("Set CC for the actual SDK HMAC replay.")
    core = root / "firmware/components/csos_core"
    device = root / "firmware/components/csos_device"
    headers = root / "firmware/managed_components/espressif__esp_websocket_client/include"
    if not (headers / "esp_websocket_client.h").is_file():
        raise SystemExit("Resolve pinned ESP-IDF managed dependencies first; see docs/DEVELOPMENT.md.")
    parent = root / ".local/tests"
    parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=parent) as directory:
        build = Path(directory)
        write_fixtures(root, build)
        includes, objects = compile_hmac(root, build, cc, env)
        for source in ("base64.c","constant_time.c"):
            obj = build / (source + ".o")
            subprocess.run([cc,"-std=c99",*includes,"-DMBEDTLS_BASE64_C","-c",
                            str(root / ".tools/idf544/components/mbedtls/mbedtls/library" / source),
                            "-o",str(obj)],check=True,env=env)
            objects.append(str(obj))
        objects.append(compile_crc(root, build, cc, env))
        executable = build / ("transport.exe" if os.name == "nt" else "transport")
        for enabled in (0, 1):
            subprocess.run([cxx, "-std=c++17", "-Wall", "-Wextra", "-Werror", f"-DCONFIG_CSOS_FRAME_TRACE={enabled}", f"-DCONFIG_CSOS_RX_EPISODES={enabled}", f"-DCONFIG_CSOS_MEDIA_TELEMETRY={enabled}", f"-DCONFIG_CSOS_INPUT_TELEMETRY={enabled}", *includes,
                            "-I", str(build), "-I", str(core / "include"),
                            "-I", str(root / "tests/native_transport/idf"), "-I", str(headers),
                            "-I", str(root / ".tools/idf544/components/tcp_transport/include"),
                            "-I", str(device / "include"),
                            "-I", str(root / "tests/native_fps/idf"),
                            "-I", str(root / ".tools/idf544/components/esp_rom/include"),
                            str(root / "tests/native_transport/transport_test.cpp"),
                            str(device / "desktop_transport.cpp"), str(device / "tls_clock.cpp"),
                            str(device / "desktop_auth.cpp"), str(device / "desktop_probe.cpp"),
                            str(device / "desktop_handshake.cpp"),
                            str(device / "desktop_session.cpp"), str(device / "frame_trace_device.cpp"), str(core / "frame_trace.cpp"),
                            str(device / "rx_audio_episode_device.cpp"), str(core / "rx_audio_episode.cpp"),
                            str(device / "media_telemetry_device.cpp"), str(core / "media_telemetry.cpp"),
                            str(device / "input_telemetry_device.cpp"), str(core / "input_telemetry.cpp"),
                            str(device / "desktop_inbox.cpp"), str(core / "desktop_receiver.cpp"),
                            str(device / "desktop_outbox.cpp"), str(core / "desktop_uplink.cpp"),
                            str(core / "desktop_protocol.cpp"), str(core / "access_settings.cpp"), *objects,
                            "-Wl,--wrap=mbedtls_platform_zeroize", "-o", str(executable)], check=True, env=env)
            subprocess.run([str(executable)], check=True, env=env)
            for scenario in ([],["idle"],["peer"],["peer-cleanup"],["pressure"],["cleanup"],["cancel"],["link"],["write"],["write-cleanup"],["allocation"],["busy"],["media"],["media-cleanup"],["admission"],["admission-missing"],["admission-write"],["socket-policy"]):
                subprocess.run([str(executable),"session",*scenario], check=True, env=env)


if __name__ == "__main__":
    main()
