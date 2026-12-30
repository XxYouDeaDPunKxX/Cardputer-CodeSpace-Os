# Reference configuration

This page describes the firmware, host and desktop recipe supplied by this
source tree. Read [Versions and updates](VERSIONI.md) before changing an installation.

## Device and firmware

| Component | Selected configuration |
| --- | --- |
| Device | M5Stack Cardputer ADV, ESP32-S3, 8 MiB flash, no PSRAM. |
| External display | 320 x 240 ILI9341 TFT with XPT2046 touch and [V2 wiring](CABLAGGIO-V2.md). |
| Firmware | Native ESP-IDF 5.4.4; the official SDK commit is checked by `tools/setup_idf.ps1`. |
| Flash layout | 24 KiB NVS at 0x9000, 4 KiB PHY at 0xf000, 2 MiB factory application at 0x10000; defined in `firmware/partitions.csv`. |
| M5Stack components | M5GFX 0.2.15 and M5Unified 0.2.10, pinned as Git submodules. |
| Image decoder | Vendored JPEGDEC 1.8.5; its source hashes and licenses are retained. |
| Managed drivers | ILI9341 2.0.1, esp_lcd_touch 1.1.2, XPT2046 1.0.6 and esp_websocket_client 1.8.0. |
| Build profile | Base defaults plus `firmware/sdkconfig.daily-use`, with a separate build directory and the user's access defaults. |
| Diagnostics | Sparse USB health records enabled by the daily-use profile; detailed frame, media, input and microphone captures disabled. |
| Bluetooth | Not included in this version. |

Dependencies are recorded in `.gitmodules`, `firmware/dependencies.lock` and
the component manifests. [Third-party notices](../THIRD_PARTY.md) identify
their sources and licenses.

The device opens the configured Codespace over authenticated WSS. Its endpoint
is a build setting; `tools/configure.py` prepares it from the user's local
configuration. The TFT shows local setup before Linux and the remote desktop
during a session. The built-in display provides local status and controls.

## Linux host

The devcontainer builds the image pinned in `.devcontainer/Dockerfile` and
installs the packages declared in `host/linux-packages.json`. That manifest
includes XFCE, Xvfb, PulseAudio, desktop applications and their system
dependencies. Python 3.12 dependencies are pinned in `host/requirements.lock`.

Bootstrap installs an identified runtime snapshot. Startup checks the checkout
against that installation instead of silently adopting edited runtime files.
The desktop profile is defined in `desktop/profile.json`.

Persistent configuration and the desktop home live under
`/workspaces/.cardputer-codespace-os`. Installed runtime code is container-local;
its control files use the devcontainer's tmpfs. Ordinary stop/start preserves
the persistent files. Rebuilding recreates the container and its managed
package baseline; applications installed outside that baseline are not part of
the reproducible image.

Port 8089 remains private. The keeper enables the bridge only after its
dependency and frame checks. The legacy `CSOS_EXPOSE_PUBLIC` input enables
that managed connection policy; it does not select public visibility in the
current implementation. See [Setup](SETUP.md) for credential requirements.

## Desktop supplied by the repository

A new Codespace installs the package groups in `host/linux-packages.json`, plus
`.devcontainer/install-desktop-extras.sh`. Together they cover the reference
computer's 41 declared system/application packages and its two user-space apps.
The extra installer uses public upstream downloads, not a private restore archive.

| Area | Recreated configuration |
| --- | --- |
| Desktop | XFCE, Xvfb, CSOS-Greybird, 120 DPI, 12 px scrollbars, accessibility window decorations and compositing off. |
| Panel | 40 px panel, 24 px icons, eleven plugins, terminal/files/browser/app-finder launchers. |
| Office and utilities | LibreOffice, PDF/image viewers, drawing, media players, archives, calculator and screenshot tool from the package manifest. |
| Additional applications | Audacity, Geany, Google Chrome 157.0.8103.38, Pencil2D 0.7.2 and JupyterLab 4.6.4. |
| Default browser | Google Chrome, seeded for a new desktop home; existing user preferences are preserved. |
| Audio | Managed PulseAudio playback and microphone devices; Cardputer volume/gain controls remain on the device. |
| Host | Matched bridge, paired desktop server, readiness/presence and process supervision. |

Chrome and Pencil2D downloads have fixed SHA-256 checks; JupyterLab runs in its
own versioned Python environment. Distribution package updates and Python
transitive dependencies can change resolved versions: this is a reproducible
application/configuration recipe, not a frozen copy of every installed byte.

No development home archive is installed. Browser accounts/history, notebooks,
documents, microphone recordings, the benchmark video and device calibration or
credentials belong to each user. The firmware and calibration procedure are
provided as source and instructions, rather than a copy of the development device.

## Verification boundaries

The development pair has been exercised on the Cardputer ADV with desktop
input, touch, playback, microphone recording and headphone output. The jack
provides headphone output; inserting headphones silences the built-in speaker.
Recording uses the onboard microphone.

The exported daily-use source compiles with example-only access settings.
PC tests exercise the core, native adapters, image codecs, paired protocol,
host and tools. The paired host also passes its tests on native Linux. The
current pair was used for desktop/video playback on the device. Hardware timing
and radio behavior depend on the complete configuration; broader hardware and
power qualification remain open. See [Troubleshooting](TROUBLESHOOTING.md) for
known limitations, including intermittent reconstruction when opening the recorder.

The full container installation recipe was source-checked without creating
another Codespace from scratch. Runtime checks reused an existing installation;
they do not establish that every upstream package remains available forever.
