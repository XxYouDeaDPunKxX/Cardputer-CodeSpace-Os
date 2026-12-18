# Changelog

## Unreleased: refoundation

- Replace the Arduino/CXL implementation with native ESP-IDF 5.4.4 firmware
  and a matched Python host using CS OS protocol 1.
- Keep local setup on the TFT before Linux and device controls/status on the
  built-in display during Linux.
- Include desktop input, calibrated touch, playback, onboard microphone capture,
  headphone routing and saved device preferences.
- Install an identified host snapshot, preserve desktop data under `/workspaces`,
  and check dependencies and a desktop frame before reporting readiness.
- Refresh the installation, use and contributor guides for this source layout.

BLE integration is unfinished.
The older performance measurements below apply only to their legacy builds.

## Previous Arduino/CXL publication

For the sequence of experiments and their matching configurations, see [Legacy milestones and versions](docs/VERSIONI.md).

- **Session recovery.** The legacy build creates its receive task before starting audio and waits for the first compatible frame. Flashing and menus were checked on the device. Session stability still needs measurement.
- **Video quality.** The client negotiates interactive JPEG payloads up to 8 KiB. The server uses a separate refinement budget. In a TFT trial, this allowed image sharpness to recover after moving windows. Audio dropouts remain.
- **Performance reference.** An earlier build reached about 15.9 FPS in an animated scene with remote audio disabled. The figure describes that particular test and provides a reference for video comparisons under matching conditions.
