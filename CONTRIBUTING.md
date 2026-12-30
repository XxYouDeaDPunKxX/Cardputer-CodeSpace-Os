# Contributing

CS OS is maintained by one person. Contributions to the firmware, Linux host,
Codespaces setup and documentation are welcome. Read [Setup](docs/SETUP.md) for
installation, [Architecture](docs/ARCHITETTURA.md) for responsibilities, and
[Development](docs/DEVELOPMENT.md) for build and test commands.

## Report a problem

Describe what you expected, what happened, and the actions that reproduce it.
Include the source revision, hardware/wiring, image-quality setting and whether
playback or microphone capture was active. For a build problem, include the
tool versions and the relevant error text.

Remove credentials, private addresses and environment identifiers from excerpts.
Do not upload a configured firmware binary, private access header, raw capture
or flash backup. See [Troubleshooting](docs/TROUBLESHOOTING.md) for first checks.

## Prepare a change

Create a fork of this repository, make your change on a branch in your fork,
and open a pull request against this repository's `main` branch. For a small
documentation correction, GitHub's file editor can guide you through the fork
and pull-request steps. See [GitHub's contribution guide](https://docs.github.com/en/get-started/exploring-projects-on-github/contributing-to-a-project)
if this is your first contribution.

Keep the change focused and explain the resulting behavior. Use the existing
module responsible for it; avoid adding another owner for the same peripheral,
session or Linux process. Add a regression test when correcting behavior that
the PC suite can exercise.

Run the relevant checks in Development. Firmware changes also need a build
against the pinned dependencies. Record what you ran and what still needs
hardware or Codespaces verification. Documentation-only changes need their
commands, paths and links checked rather than an unrelated device flash.

Desktop streaming must share the device with input, local status and audio.
When changing that path, compare against the existing behavior and check the
whole session. A video benchmark is a stress case; everyday desktop use remains
the product goal. Coordinate a hardware check before treating PC timing results
as a device performance improvement.

## Current contribution areas

- Fresh-install clarity and Codespaces bootstrap verification.
- Display reconstruction and streaming under load without regressing input or audio.
- Reproducible tests, cleanup and error recovery across firmware and Linux.

Retain upstream attribution and license notices for adapted code. See
[Third-party notices](THIRD_PARTY.md) before introducing or replacing a dependency.
