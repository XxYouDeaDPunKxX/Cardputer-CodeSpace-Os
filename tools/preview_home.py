"""Build/run the actual M5GFX local renderer headlessly; export Home/setup states."""

import argparse
import hashlib
import json
import os
import shutil
import subprocess
import zlib
from pathlib import Path


def main():
    root = Path(__file__).resolve().parents[1]
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--sdl-root", type=Path, default=os.environ.get("SDL_ROOT"))
    parser.add_argument("--cmake", default=os.environ.get("CMAKE") or shutil.which("cmake"))
    parser.add_argument("--ninja", default=os.environ.get("NINJA") or shutil.which("ninja"))
    parser.add_argument("--cxx", default=os.environ.get("CXX") or shutil.which("g++"))
    parser.add_argument("--cc", default=os.environ.get("CC") or shutil.which("gcc"))
    parser.add_argument("--out", type=Path, default=root / ".local/home-preview")
    args = parser.parse_args()
    if not all((args.sdl_root, args.cmake, args.ninja, args.cxx, args.cc)):
        parser.error("Supply SDL_ROOT, CMAKE, NINJA, CXX and CC or their corresponding options.")
    build = root / ".local/presentation-build"
    output = args.out.resolve()
    output.mkdir(parents=True, exist_ok=True)
    environment = os.environ.copy()
    environment["SDL_VIDEODRIVER"] = "dummy"
    environment["PATH"] = os.pathsep.join(
        (
            str(Path(args.cxx).resolve().parent),
            str(args.sdl_root.resolve() / "bin"),
            environment["PATH"],
        )
    )
    subprocess.run(
        [
            args.cmake,
            "-S",
            str(root / "tests/presentation"),
            "-B",
            str(build),
            "-G",
            "Ninja",
            f"-DCMAKE_MAKE_PROGRAM={args.ninja}",
            f"-DCMAKE_C_COMPILER={args.cc}",
            f"-DCMAKE_CXX_COMPILER={args.cxx}",
            f"-DSDL_ROOT={args.sdl_root.resolve()}",
        ],
        check=True,
        env=environment,
    )
    subprocess.run([args.cmake, "--build", str(build), "-j", "4"], check=True, env=environment)
    executable = build / ("home_render.exe" if os.name == "nt" else "home_render")
    subprocess.run([str(executable), str(output)], check=True, env=environment)
    text_clip_check = build / ("text_clip_check.exe" if os.name == "nt" else "text_clip_check")
    subprocess.run([str(text_clip_check)], check=True, env=environment)
    presenter_check = build / (
        "local_presenter_check.exe" if os.name == "nt" else "local_presenter_check"
    )
    subprocess.run([str(presenter_check)], check=True, env=environment)
    partial_check = build / (
        "partial_presenter_check.exe" if os.name == "nt" else "partial_presenter_check"
    )
    subprocess.run([str(partial_check)], check=True, env=environment)
    application_check = build / (
        "application_boot_check.exe" if os.name == "nt" else "application_boot_check"
    )
    subprocess.run([str(application_check)], check=True, env=environment)
    subprocess.run([str(application_check), "touch"], check=True, env=environment)
    subprocess.run([str(application_check), "menu-touch"], check=True, env=environment)
    subprocess.run([str(application_check), "guide"], check=True, env=environment)
    subprocess.run([str(application_check), "guide-touch"], check=True, env=environment)
    subprocess.run([str(application_check), "access-recovery"], check=True, env=environment)
    subprocess.run([str(application_check), "wifi-recovery"], check=True, env=environment)
    for mode in ("device-recovery", "device-recovery-cancel", "device-recovery-retry"):
        subprocess.run([str(application_check), mode], check=True, env=environment)
    for mode in ("diagnostics", "measures", "events", "info"):
        subprocess.run([str(application_check), mode], check=True, env=environment)
    fixture = build / "application-fixture.jpg"
    fixture.write_bytes(
        bytes.fromhex(
            json.loads((root / "tests/images/fixtures.json").read_text(encoding="utf-8"))["data"][
                "red420"
            ]
        )
    )
    fixture.with_suffix(".zlib").write_bytes(zlib.compress(b'\x07\xe0' * (32 * 16), level=1))
    owner_check = build / (
        "presentation_owner_check.exe" if os.name == "nt" else "presentation_owner_check"
    )
    subprocess.run([str(owner_check), str(fixture)], check=True, env=environment)
    desktop_check = build / (
        "application_desktop_check.exe" if os.name == "nt" else "application_desktop_check"
    )
    desktop_modes = (
        "normal",
        "hud-feedback",
        "cancel",
        "quarantine",
        "stop",
        "stale",
        "memory",
        "link-loss",
        "lease",
        "scroll",
        "essential",
        "essential-auth",
        "dma",
        "submit",
        "auth",
        "idle",
        "preferences",
        "preferences-old-frame",
        "save-failure",
        "save-uncertain",
        "lights",
        "lights-save-failure",
        "lights-pwm-failure",
        "lights-offline-failure",
        "lossless",
        "lossless-premature",
        "lossless-request-failure",
        "jpeg-only",
        "audio",
        "audio-start-failure",
        "audio-host-failure",
        "audio-preferences",
        "audio-save-failure",
        "calibration-skip",
        "calibration-save",
        "calibration-repeat-discard",
        "calibration-menu",
        "calibration-link-change",
        "touch",
        "touch-delayed",
        "touch-declined",
        "touch-fault",
        "calibration-recovery",
        "touch-cancel",
        "guide",
        "diagnostics",
        "measures",
        "events",
        "info",
        "device-recovery",
        "device-recovery-cancel",
        "device-recovery-release",
    )
    for mode in desktop_modes:
        subprocess.run([str(desktop_check), str(fixture), mode], check=True, env=environment)
    for mode in ("audio-preferences", "audio-save-failure"):
        subprocess.run([str(desktop_check), str(fixture), mode], check=True, env=environment)
    ble_check = build / (
        "application_desktop_ble_trial_check.exe"
        if os.name == "nt"
        else "application_desktop_ble_trial_check"
    )
    for mode in ("ble-trial", "ble-trial-refused"):
        subprocess.run([str(ble_check), str(fixture), mode], check=True, env=environment)
    fps_check = build / (
        "application_desktop_fps_check.exe" if os.name == "nt" else "application_desktop_fps_check"
    )
    for mode in desktop_modes:
        subprocess.run([str(fps_check), str(fixture), mode], check=True, env=environment)
    trace_check = build / (
        "application_desktop_trace_check.exe"
        if os.name == "nt"
        else "application_desktop_trace_check"
    )
    for mode in desktop_modes:
        subprocess.run([str(trace_check), str(fixture), mode], check=True, env=environment)
    ui_trace_check = build / (
        "application_desktop_ui_trace_check.exe"
        if os.name == "nt"
        else "application_desktop_ui_trace_check"
    )
    for mode in desktop_modes:
        subprocess.run([str(ui_trace_check), str(fixture), mode], check=True, env=environment)
    media_check = build / (
        "application_desktop_media_check.exe"
        if os.name == "nt"
        else "application_desktop_media_check"
    )
    for mode in desktop_modes:
        subprocess.run([str(media_check), str(fixture), mode], check=True, env=environment)
    input_telemetry_check = build / (
        "application_desktop_input_telemetry_check.exe"
        if os.name == "nt"
        else "application_desktop_input_telemetry_check"
    )
    for mode in desktop_modes:
        subprocess.run(
            [str(input_telemetry_check), str(fixture), mode], check=True, env=environment
        )
    microphone_trace_check = build / (
        "application_desktop_microphone_trace_check.exe"
        if os.name == "nt"
        else "application_desktop_microphone_trace_check"
    )
    for mode in (*desktop_modes, "microphone-trace"):
        subprocess.run(
            [str(microphone_trace_check), str(fixture), mode], check=True, env=environment
        )
    from PIL import Image

    health_check = build / (
        "application_desktop_usb_health_check.exe"
        if os.name == "nt"
        else "application_desktop_usb_health_check"
    )
    for refuse in (False, True):
        health_environment = environment.copy()
        health_environment.pop("CSOS_TEST_USB_REFUSE", None)
        if refuse:
            health_environment["CSOS_TEST_USB_REFUSE"] = "1"
        for mode in desktop_modes:
            subprocess.run(
                [str(health_check), str(fixture), mode], check=True, env=health_environment
            )
    files = []
    for ppm in sorted(output.glob("*.ppm")):
        with Image.open(ppm) as rendered:
            rendered.save(ppm.with_suffix(".png"))
        files.append(ppm.with_suffix(".png").name)
    (output / "evidence.json").write_text(
        json.dumps(
            {
                "status": "simulated Home/setup states; real production M5GFX renderer; no hardware qualification",
                "source_commit": subprocess.check_output(
                    ["git", "rev-parse", "HEAD"], cwd=root, text=True
                ).strip(),
                "working_tree": subprocess.check_output(
                    ["git", "status", "--porcelain"], cwd=root, text=True
                ).splitlines(),
                "source_sha256": {
                    str(path.relative_to(root)).replace("\\", "/"): hashlib.sha256(
                        path.read_bytes()
                    ).hexdigest()
                    for directory in (
                        root / "firmware/components/csos_core",
                        root / "firmware/components/csos_ui",
                        root / "tests/presentation",
                    )
                    for path in sorted(directory.rglob("*"))
                    if path.is_file()
                },
                "tool_sha256": hashlib.sha256(Path(__file__).read_bytes()).hexdigest(),
                "files": files,
            },
            indent=2,
        )
        + "\n",
        encoding="utf-8",
    )
    print(f"Home/setup previews exported to {output}")


if __name__ == "__main__":
    main()
