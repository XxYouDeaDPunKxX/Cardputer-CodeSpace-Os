# Cardputer Code Space OS

CS OS uses an M5Stack Cardputer ADV and an external touch display to control an
XFCE Linux desktop running in GitHub Codespaces. Before connecting, the external
display shows setup and connection controls. During a desktop session it shows
Linux, while the Cardputer's built-in display shows local status and controls.

The project is in active development. Desktop input, touch, playback, microphone
recording and headphone output have been tested on the development hardware.
Video and audio can degrade under load. Bluetooth integration is unfinished and
is not yet a working Linux adapter. See [current limitations](docs/TROUBLESHOOTING.md).

## Start here

| What you want to do | Guide |
| --- | --- |
| Install CS OS for the first time | [Setup](docs/SETUP.md) |
| Use the keyboard, touch and device controls | [User guide](docs/CONTROLLI.md) |
| Check the parts and display wiring | [Hardware](docs/HARDWARE.md) and [V2 wiring](docs/CABLAGGIO-V2.md) |
| Fix a connection, display or audio problem | [Troubleshooting](docs/TROUBLESHOOTING.md) |
| Build, test or contribute changes | [Contributing](CONTRIBUTING.md) |
| Find the detailed documentation | [Guide index](docs/README.md) |

## Install CS OS

You need a Cardputer ADV, the supported 2.8-inch ILI9341 TFT with XPT2046 touch,
a USB data cable, Wi-Fi and a GitHub account with access to Codespaces.
Codespaces usage consumes your account's allowance or incurs charges under your plan.

1. Check the [V2 wiring](docs/CABLAGGIO-V2.md).
2. Follow [Setup](docs/SETUP.md) to create the Linux host and prepare your own access settings.
3. Build and flash the firmware for your Codespace, then follow the first-connection steps.

The firmware and Linux server must come from the same supported version. If you
already use the previous Arduino/CXL publication, read the [update notes](docs/VERSIONI.md)
before replacing either side.

## Use the desktop

Choose your Wi-Fi network on the Cardputer. The local connection screen shows
which parts are ready; starting the Codespace and connecting to its desktop are
separate actions. The [user guide](docs/CONTROLLI.md) covers calibration, keyboard
and pointer controls, audio settings, microphone use and ending a session.

Disconnecting the desktop leaves the Codespace running. Stop it when you no
longer need it to avoid consuming allowance while idle.

## Verification status

The current client/server pair has been used on the development Cardputer ADV
and Codespace. Automated checks cover the core, native adapters, image codecs, protocol and
host. The
[reference configuration](docs/SYSTEM.md) lists the tested hardware, software
versions and remaining checks.

## Contributing

The [contribution guide](CONTRIBUTING.md) explains how to set up the development
tools, run checks and report a reproducible problem. Start with the
[architecture](docs/ARCHITETTURA.md) for the firmware/Linux responsibilities and
use [Development](docs/DEVELOPMENT.md) for the deeper build, protocol and debug details.

See the [changelog](CHANGELOG.md), [version notes](docs/VERSIONI.md) and
[third-party notices](THIRD_PARTY.md) for changes and component sources.
