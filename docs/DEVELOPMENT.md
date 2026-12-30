# Build and test

Follow [Setup](SETUP.md) for the primary Windows firmware build and your first
connection. This page adds the PC checks and diagnostics used when contributing.
Run commands from the repository root.

## Dependencies

Initialize the Git submodules and install ESP-IDF using `tools/setup_idf.ps1`
as described in Setup. Complete a firmware build before running the native
tests: it resolves the pinned managed drivers used by those tests. Some tests
also compile the SDK's own CRC, HMAC and parser sources from `.tools/idf544`.

The PC suite additionally needs a C17/C++17 compiler and Node.js. The Windows
export checks used GCC 16.2.0 and Node.js 24.14.0. You can use the GCC and G++
executables from [w64devkit](https://github.com/skeeto/w64devkit); add its `bin`
directory to this terminal's PATH, or set `CC` and `CXX` to those executables.

Prepare a separate Python environment for the host tests:

```powershell
$Python312 = py -3.12 -c "import sys; print(sys.executable)"
& $Python312 -m venv .tools/host-python
$HostPython = (Resolve-Path .tools/host-python/Scripts/python.exe).Path
& $HostPython -m pip install -r host/requirements.lock
```

This environment is separate from the SDK's Python environment. Keep the
dependency pins; `tools/test_host.py` verifies their installed versions.

## Run the PC suite

With the compiler and Node.js available:

```powershell
& $HostPython -B tools/test.py
```

The runner compiles and executes the core and native-adapter replays, image
checks, protocol tests, host tests, Node checks and tool tests. It uses
`.local/tests` for temporary outputs and exits nonzero on failure. Individual
groups can be run with the corresponding `tools/test_*.py` entrypoint.

Linux-only tests are skipped on Windows. The Windows suite does not establish
Linux process cleanup, native tmpfs behavior, fresh Codespace startup or radio
performance. Record those checks separately when changing the relevant code.

## SonarQube Cloud

The public repository uses automatic analysis configured by
[`.sonarcloud.properties`](../.sonarcloud.properties). It separates application
source from tests and leaves pinned upstream libraries outside this project's
source scope. GTK theme CSS uses GTK node selectors, so it is excluded from
browser CSS analysis. See the [automatic analysis configuration reference](https://docs.sonarsource.com/sonarqube-cloud/advanced-setup/automatic-analysis).

Review findings against the actual callers and data flow before changing code.
Record a source-specific explanation in SonarCloud when a finding is a false
positive. Keep quality gate thresholds and runtime safety checks intact.

Build, setup and diagnostic CLIs run with the local operator's permissions.
Their path and compiler options accept trusted operator input. They are not
sandboxed agent tools; exposing them through a service or an agent requires
an explicit policy for allowed paths and executables.

## Keep build configurations separate

`tools/build.ps1` accepts `-BuildPath` and `-ExtraSdkconfigDefaults`. Use a new
build directory when changing profiles: an existing generated `sdkconfig` can
take precedence over new defaults. Setup's daily-use command keeps detailed
diagnostic captures disabled. Bluetooth controller and adapter code is not part
of this source version.

For host changes, installation and startup are separate bootstrap operations.
Startup verifies its installed snapshot and rejects drift. Stop the active
services through the owned supervision path before installing a source
update; do not overwrite a running snapshot or delete its ownership records.

## USB diagnostics

`tools/monitor.py` delegates to ESP-IDF Monitor for an explicitly selected port
and matching build. It does not build or flash. First validate its plan without
opening a device:

```powershell
$env:IDF_TOOLS_PATH = (Resolve-Path .tools/idf544-tools).Path
& $IdfPython -B tools/monitor.py --build .local/user-firmware --port COM_PORT --dry-run
```

Here `$IdfPython` is the SDK interpreter selected in Setup. Replace `COM_PORT`
with the identified firmware console port. Without `--dry-run`, the monitor
opens that port and saves its capture under `.local/device-captures`.
The build's ELF must match the installed firmware for decoded diagnostics.

Keep raw captures and firmware binaries private. Review an issue report for
credentials, access settings, local paths and device identifiers before sharing
it. Include the source revision, build profile, symptom and relevant sanitized
error text rather than uploading a full flash backup.

## Additional checks

| Tool | Purpose and prerequisites |
| --- | --- |
| `tools/preview_home.py` | Compile the actual M5GFX renderers and application replays with SDL2, CMake, Ninja and the pinned component sources. Outputs use synthetic data. Run `--help` for the required tool paths. |
| `tools/test_linux_*.py` | Focused checks of native Linux desktop, audio, bridge, presence and runtime ownership. Windows replays do not replace them. |
| `tools/media_report.py` | Read saved aggregate media logs. Compare complete, matched phases; a counter alone does not establish an audible skip or visual defect. |
| `tools/capture_video_sequence.py` | Optional host capture for reproducing image-planning problems. Captured desktop content is private; collect only what a specific investigation needs. |
| `tools/test_device_ui.py` | Opt-in tests of a matching diagnostic firmware through its real input/UI loop. Requires an explicit port, build and private output directory; it does not flash firmware. |

Run the relevant tool's `--help` before a diagnostic. Keep diagnostic build
directories separate from ordinary builds and retain the correct ELF for every
capture. Do not enable all observers in a daily-use build.
