# Troubleshooting

Start with the symptom below. Keep the firmware and host on the same supported
source version; the previous Arduino/CXL server is not compatible with this client.

## The PC cannot find the Cardputer

Use a USB data cable. The normal firmware and ROM bootloader can appear as
different ports. For installation, switch OFF, hold G0, connect USB and release
G0 as described in [Setup](SETUP.md#5-back-up-and-install). Identify the port
that appeared rather than reusing a COM number from another device.

## The firmware build cannot find its tools

Run the setup script from the repository root with Python 3.12. Keep the clone,
SDK, tools and Python in short paths without spaces or parentheses. Initialize
the pinned submodules; do not replace them with a library manager's latest
version. Use the SDK interpreter selected in [Setup](SETUP.md), not an unrelated
Python environment. The deeper prerequisites are in [Development](DEVELOPMENT.md).

## Wi-Fi does not connect

Open the Wi-Fi network list and check the connection result. Rescan if needed
and correct the password. A profile is stored only after its connection test
succeeds. The access preset does not contain Wi-Fi settings. Passwords are
displayed in clear text so typing errors can be checked on the device.

## The Codespace is running but the desktop is unavailable

Running describes the cloud computer, not readiness of the Linux desktop and
bridge. Wait for the devcontainer setup to finish, then check desktop readiness
again. On a new installation, verify that all required Codespaces secrets have
repository access, including the token's expiry setting and the connection
enable input. See [Prepare your Codespaces secrets](SETUP.md#1-prepare-your-codespaces-secrets).

Port 8089 should stay private. The keeper closes the bridge when its checks or
credential policy fail. Making the port public bypasses neither a host setup
failure nor the bridge's own authentication.

If the secrets were added late, follow the create/start recovery commands in
Setup. They preserve existing host configuration. Editing a GitHub secret alone
does not replace a stored value. If the device's Start/Stop result is uncertain,
use Check status before repeating the action.

## Access settings changed but the device still connects to the old host

Check both the saved access settings and the compiled WSS hostname. This version
builds the endpoint into the firmware. Rebuild for a different Codespace using
its matching name and `wss_host`; also review any access record already stored
on the device. A first-install preset seeds only a missing archive.

## Touch is disabled or inaccurate

Complete the [stylus calibration](CONTROLLI.md#calibrate-the-stylus) before Linux.
It has nine calibration targets and eight verification targets. Press Enter to
save after verification; R repeats and Opt discards the new result. Saving
returns to Home. Connect again to open Linux.

You can use the keyboard without calibration. Touch also pauses during local
menus and the control modes described in [Controls](CONTROLLI.md); that behavior
does not require another calibration.

## Audio is quiet or the microphone does not record

Playback and microphone activation are separate. Check Volume and Output gain
for listening, and Microphone gain for recording. Enable the microphone for
the current session and select the remote microphone in the Linux recorder.
The jack carries headphone output; a headset microphone is not used as input.

Volume and both gain values are saved, but microphone activation is explicit
each session. Diagnose recording with playback stopped before adding video or
other simultaneous load. The benchmark video is a stress case, not a guarantee
of simultaneous conferencing performance.

## The mirrored image does not reconstruct correctly

Use Refresh image, then check whether the symptom recurs. Keep the source
version, image-quality setting, microphone/playback state and the action that
triggered it in a report. A successful refresh does not establish a fix.

An intermittent reconstruction failure was observed when opening the recorder
with the microphone active. It did not reproduce in the repeat collection and
remains unconfirmed. Moving the pointer over a damaged region is not a permanent
repair. See [Reference configuration](SYSTEM.md) for the verification boundaries.

## Linux remains active after disconnecting

Disconnect only closes the desktop connection. Use Stop Codespace and confirm,
or stop the instance from GitHub, then verify its stopped state. Switching off
the Cardputer alone does not immediately stop the cloud computer.

## Bluetooth does not provide a Linux adapter

That integration is unfinished. BLE trial controls in diagnostic builds test
controller resources; they do not provide normal discovery, pairing or a usable
keyboard/mouse connection. Ordinary installation keeps that trial disabled.

## Share a report

Include the source revision, build profile, symptom and actions needed to
reproduce it. Remove tokens, passwords, private addresses and device identifiers
from diagnostic excerpts. Keep full flash backups, configured firmware binaries
and raw captures private. See [Contributing](../CONTRIBUTING.md).
