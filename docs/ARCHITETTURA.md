# Architecture

The Cardputer ADV handles the keyboard, touch input, audio and displays. Its
built-in screen shows local controls and session status. The external 320 × 240
TFT shows setup before connection and the remote Linux desktop during a session.
Linux runs in the Codespace.

## From Cardputer to desktop

1. The client opens WSS through private Codespace port 8089. The bridge checks
   its username and password and forwards the connection to the loopback desktop
   server on port 5901. The desktop handshake verifies the PIN using HMAC-SHA256.
2. The server captures the XFCE desktop on Xvfb and sends bounded image updates.
   JPEG, lossless and packed lossless records are negotiated by the paired
   protocol. The client decodes and presents them on the TFT.
3. The host translates keyboard and pointer actions into X11 input. Touch uses
   the displayed frame's coordinates. Panning changes the desktop viewport.
4. The paired audio stream runs at 12 kHz. PulseAudio supplies virtual devices
   for Linux playback and the Cardputer's onboard microphone.

The [protocol guide](PROTOCOL.md) links the codecs, limits and shared fixtures.
The bridge credentials, desktop PIN and GitHub token have separate roles even
though Setup prepares them together.

## Source layout

| Directory | Responsibility |
| --- | --- |
| `firmware/components/csos_core` | Device application state, bounded data models, protocol and control rules. |
| `firmware/components/csos_device` | Native hardware, storage, network, display, input and audio adapters. |
| `firmware/components/csos_ui` | Local screen composition and presentation. |
| `firmware/main` | Firmware entry and composition. |
| `host/csos_host` | Authentication, paired sessions, image/audio streams, Linux resources and lifecycle ownership. |
| `desktop` | Desktop profile, launchers and theme adjustments. |
| `.devcontainer` | Container image and create/start hooks. |
| `tests`, `tools` | PC replays, codec checks and build/diagnostic entrypoints. |

## Startup and state

The devcontainer installs dependencies and invokes the source bootstrap hooks.
Create installs a runtime snapshot and provisions missing configuration from
Codespaces secrets. Start checks the installed snapshot before supervision;
it does not silently adopt edited runtime files.

Supervisor manages the desktop, paired server, authenticated bridge, port keeper
and presence service. The keeper checks dependencies and an actual frame before
declaring readiness. A running Codespace is therefore separate from an available
desktop. The desktop profile applies CSOS-Greybird and the small-screen panel
and window settings.

Persistent configuration and the desktop home belong to the `/workspaces`
state directory. Runtime installation is container-local and control ownership
uses tmpfs. Startup and cleanup preserve unresolved ownership rather than erase
records and assume the old process has stopped.

The [setup guide](SETUP.md) covers installation and access. The
[reference configuration](SYSTEM.md) lists versions and verification boundaries;
[Development](DEVELOPMENT.md) describes the checks used when changing these paths.
