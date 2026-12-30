# Release notes

## Current source snapshot

- Native ESP-IDF 5.4.4 firmware for Cardputer ADV with the reference TFT/touch
  wiring and a 2 MiB application partition.
- A paired Python server and XFCE desktop recipe for GitHub Codespaces.
- Keyboard, pointer, touch calibration, speaker/headphone playback, onboard
  microphone capture and saved device preferences.
- Local setup on the external TFT before connection; local status and settings
  on the built-in display while Linux is open.
- Managed private-port access, runtime snapshots, readiness checks and persistent
  desktop data under `/workspaces`.
- Source build, installation, configuration, updates, controls, troubleshooting
  and contributor documentation, with tests and pinned upstream components.

Bluetooth is not included. Streaming can degrade under load. See
[Reference configuration](docs/SYSTEM.md) for verification limits and
[Versions and updates](docs/VERSIONI.md) before changing an installation.
