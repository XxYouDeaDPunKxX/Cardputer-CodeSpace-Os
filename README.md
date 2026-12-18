# Cardputer Code Space OS

CS OS uses an M5Stack Cardputer ADV and an external touch display to control an
XFCE Linux desktop running in GitHub Codespaces. The Cardputer provides the
keyboard, pointer and stylus controls, displays, speaker and microphone. The
Codespace runs Linux, the applications and the remote server.

Before connecting, the external TFT shows Home, network setup and connection
status. Once connected, it shows Linux. The Cardputer's small screen keeps the
local status and controls available while you work.

[Install](#install-cs-os) · [Controls](#use-the-desktop) · [Contribute](#status-and-contributing) · [All guides](docs/README.md)

## Screens

| Linux desktop on the external TFT | Home before connecting (320 x 240) |
| --- | --- |
| ![XFCE desktop example](docs/images/desktop-xfce.png) | ![Current Home with sample network and desktop-ready status](docs/images/current-ready.png) |

*The Linux image is a legacy desktop capture; the current version retains that
profile. Device images below and above come from the current firmware's actual
C++ renderers with synthetic data. They are previews, not hardware photographs
or performance measurements.*

| Built-in display: Type | Built-in display: Control | Quick controls |
| --- | --- | --- |
| ![Current Type mode with keyboard and modifier hints](docs/images/current-hud-operational-type.png) | ![Current Control mode with pointer, pan, zoom and scroll hints](docs/images/current-hud-operational-control.png) | ![Current quick menu for microphone, playback, audio levels and tools](docs/images/current-hud-session-controls.png) |

## What you can do

- Use a Linux desktop with a browser, office applications, editors, drawing and
  media tools. The theme, panel and window controls are adjusted for the small display.
- Type from the Cardputer keyboard, move the pointer, click, drag, scroll, zoom
  and pan. Use the stylus after calibrating your touch display.
- Play Linux audio through the speaker or headphones, and record from the
  onboard microphone. Adjust volume and microphone/output gain on the Cardputer.
- Select Wi-Fi from scan results, save networks and access settings, and adjust
  brightness, image quality and FPS without leaving the device controls.
- Keep desktop files and preferences across normal stop/start. The repository
  provides the firmware, Linux host, desktop configuration and application recipes.

The project is in active development. Audio and video can degrade under load.
Bluetooth integration is unfinished and does not yet provide a working Linux
adapter. See [known limitations](docs/TROUBLESHOOTING.md).

## What you need

| Item | Requirement |
| --- | --- |
| Device | M5Stack Cardputer **ADV**. |
| Display | Supported 2.8-inch ILI9341 TFT with XPT2046 touch, using **V2 wiring**. |
| Connections | A USB data cable for flashing, and Wi-Fi for the remote desktop. |
| Cloud account | Your GitHub account with Codespaces available. |
| Build computer | The walkthrough uses Windows, Git, PowerShell 7 and Python 3.12. |

Power off and unplug the device before wiring. Follow the
[V2 pin table and diagram](docs/CABLAGGIO-V2.md), including the shared SPI lines,
touch IRQ and backlight connections. The external display's microSD pins are
left disconnected. [Hardware](docs/HARDWARE.md) lists the parts and connections.

Codespaces consumes your account's allowance or incurs charges under your plan.
Disconnecting the desktop does not stop the Codespace; stop it when finished.

## Install CS OS

Install the firmware and host from the same source version. The current native
client/server pair replaces the previous Arduino/CXL implementation. Read the
[update notes](docs/VERSIONI.md) before replacing an older installation.

The steps below cover the installation path. [Setup](docs/SETUP.md) includes
the detailed explanations and recovery instructions.

### 1. Create your Linux desktop

In GitHub **Settings > Codespaces > New secret**, add these secrets and give
each one access to this repository:

| Secret | Value |
| --- | --- |
| `CSOS_BRIDGE_USER` | Your bridge username. |
| `CSOS_BRIDGE_PASSWORD` | Your bridge password. |
| `CSOS_CXL_PIN` | Your desktop PIN. |
| `CSOS_GH_TOKEN` | Your GitHub access token. The walkthrough uses a classic token with the `codespace` scope. |
| `CSOS_GH_TOKEN_EXPIRES` | The token's expiration date, as `YYYY-MM-DD`. |
| `CSOS_EXPOSE_PUBLIC` | `1`, to enable the managed connection. Despite this legacy name, port 8089 stays **private**. |

For a token without expiry, use `CSOS_GH_TOKEN_NO_EXPIRY=1` instead of
`CSOS_GH_TOKEN_EXPIRES`. See [token and secret setup](docs/SETUP.md#1-prepare-your-codespaces-secrets)
for the authentication details, including temporary session tokens.

Open **Code > Codespaces > Create codespace** on this repository and wait for
setup to finish. The image installs XFCE, the server and desktop applications:
Chrome, LibreOffice, Audacity, Geany, Pencil2D, JupyterLab, PDF/image viewers,
media players, archive tools and utilities. Chrome is the initial browser.

In the Codespace terminal, obtain its name:

```bash
printenv CODESPACE_NAME
```

Keep it for the firmware configuration. Leave forwarded port **8089** private.
If you added secrets after creation, follow the
[setup recovery steps](docs/SETUP.md#2-create-the-linux-desktop).

### 2. Build the firmware on your PC

In PowerShell 7, clone to a short path without spaces and install the pinned SDK:

```powershell
git clone --recurse-submodules https://github.com/XxYouDeaDPunKxX/Cardputer-CodeSpace-Os.git C:\csos
Set-Location C:\csos
$Python312 = py -3.12 -c "import sys; print(sys.executable)"
& .\tools\setup_idf.ps1 -Python $Python312
$IdfPython = (Resolve-Path .\.tools\idf544-tools\python_env\idf5.4_py3.12_env\Scripts\python.exe).Path
New-Item -ItemType Directory -Force .local | Out-Null
Copy-Item config/device.example.json .local/device.json
```

Keep this terminal open. Edit `.local/device.json` and replace all six example values:

| Field | Value |
| --- | --- |
| `codespace_name` | The name printed by `printenv CODESPACE_NAME`. |
| `wss_host` | That name followed by `-8089.app.github.dev`, without a protocol prefix or slash. |
| `github_token` | Your GitHub access token. |
| `bridge_user`, `bridge_password`, `cxl_pin` | The same values as the corresponding Codespaces secrets. |

Wi-Fi is selected on the Cardputer. Generate the private preset and build:

```powershell
& $IdfPython -B tools/configure.py --config .local/device.json
& .\tools\build.ps1 -Python $IdfPython -BuildPath .local/user-firmware -ExtraSdkconfigDefaults @('firmware/sdkconfig.daily-use', '.local/private-access/sdkconfig.defaults')
```

The build produces the application, bootloader and partition table. Keep your
configuration and built firmware private: they contain your credentials.
The hostname is a build setting, and the preset seeds only a missing saved
access archive. See [configuration details](docs/SETUP.md#4-add-your-access-settings-and-build).

### 3. Back up and flash the Cardputer

Switch the Cardputer **OFF**, hold **G0**, connect the USB data cable, then release
G0. Identify its bootloader port in Device Manager. Replace `COM_PORT` below
with that port, such as `COM7`.

First read the full flash backup and wait for success. Its size must be
8,388,608 bytes. Keep it private; it can contain your saved credentials.

```powershell
& $IdfPython -m esptool --chip esp32s3 --port COM_PORT read_flash 0 0x800000 .local/cardputer-before.bin
```

Install the files generated together by the build:

```powershell
& $IdfPython .tools/idf544/tools/idf.py -C firmware -B .local/user-firmware -p COM_PORT flash
```

Restart normally with G0 released. Do not mix the native build with old Arduino
images or assume flashing migrates existing settings. See
[flashing and recovery details](docs/SETUP.md#5-back-up-and-install).

### 4. Open your first session

1. On Home, open **Manage > Network and access > Wi-Fi networks**. Scan, select
   your network and enter the password. **R** scans again.
2. Check the Wi-Fi, Codespace and desktop states. If needed, choose **Start Codespace**,
   then **Check status** or **Check desktop** until the desktop is ready.
3. Choose **Connect**. Starting the Codespace and opening Linux are separate actions.
4. If prompted, calibrate the stylus: nine calibration targets, eight verification
   targets, then **Enter** to save. You return to Home; choose **Connect** again.
   You can also continue using the keyboard with touch disabled.

The [calibration guide](docs/CONTROLLI.md#calibrate-the-stylus) explains the
repeat/discard actions and later recalibration.

## Use the desktop

| What you want to do | How |
| --- | --- |
| Type in Linux | Tap **Opt** until the small screen shows **Type**. |
| Move the pointer | Tap **Opt** for **Control**, then use the direction keys. |
| Click or drag | In Control, **Enter** clicks; **Space** starts/releases a drag. Hold Enter at least 0.6 seconds for right-click. |
| Use touch | Tap the TFT to left-click; hold the stylus still for at least 0.6 seconds to right-click. |
| Pan or zoom | In Control, **E/A/S/D** pans the view; **minus/equals** changes zoom. |
| Move a window | In Control, **F** starts window movement; directions move it, Enter accepts and Esc cancels. |
| Open local settings | Hold **Opt** for one second. During Linux, settings use the small screen and the TFT stays on Linux. |
| Adjust audio | Use the quick audio-level controls for Volume, Output gain and Microphone gain. Playback and microphone activation are separate. |
| Read on-device help | Open **Tools > Help and status > Guide**. |
| End the session | **Disconnect** leaves Linux running. Use **Codespace > Stop Codespace** and confirm to stop the cloud computer. |

Headphones mute the built-in speaker when plugged in. The jack is for output;
recording uses the onboard microphone. Volume, both gains, brightness, video
quality and FPS preferences are saved. The microphone is enabled explicitly
for each session. Settings editors display values, including passwords, in clear text.

The [full controls guide](docs/CONTROLLI.md) covers modifiers, shortcuts, view
modes, touch behavior, image quality, brightness and all local menus.

## Files, applications and restarts

Desktop files and preferences live in persistent storage under `/workspaces`.
Ordinary stop/start preserves them and installed applications, while open
processes and windows end. A container rebuild recreates the managed Linux
baseline and retains the persistent desktop data. Applications installed outside
that baseline need separate rebuild handling.

Each user provides their own access and data. Personal browser profiles, notebooks,
microphone recordings and the development benchmark video are not included. The
[desktop baseline](docs/SYSTEM.md#desktop-supplied-by-the-repository) lists the
applications, versions and configuration supplied by the repository.

## Status and contributing

The development Cardputer has been used with desktop input, touch, playback,
microphone recording and headphone output. PC checks cover the core, native
adapters, image codecs, paired protocol, host and tools. The latest application
packaging additions were reviewed without another complete image installation.
Streaming can degrade under load and Bluetooth integration is unfinished.
[Troubleshooting](docs/TROUBLESHOOTING.md) covers known issues and recovery.

I maintain CS OS on my own. Contributions to reliability, streaming performance,
setup, documentation and tests are welcome. Start with [Contributing](CONTRIBUTING.md)
and [Development](docs/DEVELOPMENT.md). The main source directories are `firmware/`,
`host/`, `desktop/` and `.devcontainer/`.

| More detail | Guide |
| --- | --- |
| Parts and wiring | [Hardware](docs/HARDWARE.md), [V2 wiring](docs/CABLAGGIO-V2.md) |
| Full controls | [User guide](docs/CONTROLLI.md) |
| Setup and recovery | [Installation](docs/SETUP.md), [Troubleshooting](docs/TROUBLESHOOTING.md) |
| Design and protocol | [Architecture](docs/ARCHITETTURA.md), [Protocol](docs/PROTOCOL.md) |
| Build and test | [Development](docs/DEVELOPMENT.md), [Contributing](CONTRIBUTING.md) |
| Current and older versions | [Changelog](CHANGELOG.md), [Versions and historical packages](docs/VERSIONI.md) |
| Dependencies and attribution | [Reference configuration](docs/SYSTEM.md), [Third-party notices](THIRD_PARTY.md) |

The [previous Arduino/CXL version](https://github.com/XxYouDeaDPunKxX/Cardputer-CodeSpace-Os/tree/legacy-arduino-cxl)
is retained for reference. Its client and server are a separate pair; use its own
instructions when reproducing that version.
