# Install CS OS from source

This guide prepares both parts of CS OS: the Linux desktop in your GitHub
Codespace and the firmware on your Cardputer ADV. Build them from the same
checkout version. Read [version and update notes](VERSIONI.md) before replacing
an existing installation or changing a device's flash layout.

The firmware is the program that runs on the Cardputer. You build it on your PC
for your Codespace address; this installation path has no generic firmware
download. After installation, the Cardputer connects to Linux over Wi-Fi without
needing the PC used to build it.

## Before you start

You need a Cardputer ADV, the supported 2.8-inch ILI9341 TFT with XPT2046 touch,
a USB data cable, Wi-Fi and a GitHub account with Codespaces available. Check
the [hardware](HARDWARE.md) and [V2 wiring](CABLAGGIO-V2.md) before connecting
power. The external display's microSD connections are not used.

Install [Git for Windows](https://git-scm.com/download/win),
[PowerShell 7](https://learn.microsoft.com/en-us/powershell/scripting/install/installing-powershell-on-windows)
and [Python 3.12 with the Windows launcher](https://www.python.org/downloads/release/python-31210/)
on your PC. Open **PowerShell 7** from the Windows Start menu for steps 3–5.
Steps 1–2 use GitHub and the terminal inside your Codespace, not that PC terminal.
Run the commands in order and stop if a command reports an error.

Use a short local path such as `C:\csos`; Python,
ESP-IDF and its tools also need paths without spaces or parentheses. See
[Espressif's Windows prerequisites](https://docs.espressif.com/projects/esp-idf/en/v5.4.4/esp32s3/get-started/windows-setup.html).

Codespaces consumes your account's allowance or incurs charges under your plan.
Stop the Codespace after use; disconnecting the Cardputer does not stop it.

## 1. Prepare your Codespaces secrets

Choose a bridge username, bridge password and desktop PIN for CS OS. These are
values you choose for this installation, not your GitHub login or Wi-Fi password.
Keep them: you will enter the same values in the firmware configuration.

Create the GitHub token using the steps below. Then click your GitHub profile
picture and open **Settings > Codespaces > New secret**. For each table row,
create a secret with that exact name and your own value, and give it access to
the repository where you will create the Codespace.
[GitHub's secret setup guide](https://docs.github.com/en/codespaces/managing-your-codespaces/managing-your-account-specific-secrets-for-github-codespaces)

| Secret | What to enter |
| --- | --- |
| `CSOS_BRIDGE_USER` | A username for the CS OS bridge. |
| `CSOS_BRIDGE_PASSWORD` | A password for that username. |
| `CSOS_CXL_PIN` | The desktop PIN; the name is retained for configuration compatibility. |
| `CSOS_GH_TOKEN` | Your GitHub access token for this Codespace. |
| `CSOS_GH_TOKEN_EXPIRES` | The token's expiration date, in `YYYY-MM-DD` form. |
| `CSOS_EXPOSE_PUBLIC` | `1`, to enable the managed desktop connection. Despite this legacy name, the current server keeps port 8089 private. |

For a token with no expiry, set `CSOS_GH_TOKEN_NO_EXPIRY=1` instead of
`CSOS_GH_TOKEN_EXPIRES`. Set only one expiry option.

### Create your GitHub token

A token is a credential that lets the Cardputer access your Codespace without
your GitHub account password. This walkthrough uses a classic token:

1. In your GitHub account's **Settings**, open **Developer settings > Personal
   access tokens > Tokens (classic)**.
2. Choose **Generate new token > Generate new token (classic)**. Give it a name
   you will recognize and choose an expiration date.
3. Select the **codespace** scope and generate the token.
4. Copy it for `CSOS_GH_TOKEN` and later `github_token` in the firmware settings.
   Store it privately; GitHub does not show the full value again.
5. Put its chosen expiration date in `CSOS_GH_TOKEN_EXPIRES`, using `YYYY-MM-DD`.

[GitHub's token creation instructions](https://docs.github.com/en/authentication/keeping-your-account-and-data-secure/managing-your-personal-access-tokens#creating-a-personal-access-token-classic)
describe the account controls. Use the account that owns the Codespace.
Fine-grained tokens have separate permissions for reading Codespace state and
controlling its lifecycle; their
configuration is outside this walkthrough. [Codespaces API authentication](https://docs.github.com/en/rest/codespaces/codespaces)

The firmware also presents its configured token to the private forwarded port.
GitHub documents private-port authentication using a session `GITHUB_TOKEN`,
which changes after stop/start. Do not copy a temporary session token into
the firmware and assume it survives restarts.
[GitHub's port authentication guide](https://docs.github.com/en/codespaces/developing-in-a-codespace/forwarding-ports-in-your-codespace)

## 2. Create the Linux desktop

On the repository's GitHub page, select **Code > Codespaces > Create codespace**
for the version you are installing. Wait for container creation and its setup
commands to finish. The devcontainer installs the desktop applications and
dependencies, creates the host configuration from your secrets, and starts the
services. [GitHub's creation guide](https://docs.github.com/en/codespaces/developing-in-a-codespace/creating-a-codespace-for-a-repository)

The image also installs Audacity, Geany, Chrome, Pencil2D and JupyterLab, with
Chrome selected as the initial browser. The [reference configuration](SYSTEM.md#desktop-supplied-by-the-repository)
lists the desktop settings and application sources. Personal recordings, test
videos, notebooks and browser profiles are not included.

Once the browser editor opens, use **Terminal > New Terminal** to open its
terminal panel. This terminal runs commands on the remote Linux computer.
Run:

```bash
printenv CODESPACE_NAME
```

Keep the result for step 4. In the **Ports** tab, port **8089** should remain
**Private**. The server checks its dependencies and a desktop frame before
reporting the connection ready. A running Codespace alone does not mean its
desktop is ready yet.

If you added secrets after creation, stop and restart the Codespace so GitHub
supplies them. For an installation that did not have its credentials at first
setup, run these commands from the repository root in the Codespace terminal:

```bash
PYTHONPATH=host python3.12 -B -m csos_host.bootstrap create --source . --state /workspaces/.cardputer-codespace-os
PYTHONPATH=host python3.12 -B -m csos_host.bootstrap start --source . --state /workspaces/.cardputer-codespace-os
```

Provisioning preserves existing configuration. Changing a GitHub secret does
not overwrite a value already saved in the host's configuration.
See [Configuration](CONFIGURATION.md) when renewing a token or replacing saved
credentials.

## 3. Prepare the firmware tools on your PC

Clone the project with its pinned M5Stack components:

```powershell
git clone --recurse-submodules https://github.com/XxYouDeaDPunKxX/Cardputer-CodeSpace-Os.git C:\csos
Set-Location C:\csos
$Python312 = py -3.12 -c "import sys; print(sys.executable)"
& .\tools\setup_idf.ps1 -Python $Python312
$IdfPython = (Resolve-Path .\.tools\idf544-tools\python_env\idf5.4_py3.12_env\Scripts\python.exe).Path
```

The setup script installs the project's pinned ESP-IDF 5.4.4 and ESP32-S3 tools
under `.tools`, and checks the dependency commits. It does not flash the device.
Keep this terminal open for the remaining commands.

If PowerShell blocks a local script, allow it for this terminal only, then
repeat the blocked command:

```powershell
Set-ExecutionPolicy -Scope Process -ExecutionPolicy Bypass
```

## 4. Add your access settings and build

Create your local configuration once:

```powershell
New-Item -ItemType Directory -Force .local | Out-Null
Copy-Item config/device.example.json .local/device.json
```

Open `.local/device.json` in a text editor; you can type
`notepad .local/device.json` in the same PowerShell terminal. Replace only the
six example values, keeping the field names, double quotes and commas. Save the
file before continuing:

| Field | What to enter |
| --- | --- |
| `codespace_name` | The result of `printenv CODESPACE_NAME`. |
| `wss_host` | That name followed by `-8089.app.github.dev`, with no `https://`, slash or port suffix. |
| `github_token` | Your token for the Codespace. |
| `bridge_user`, `bridge_password`, `cxl_pin` | The same values as the three corresponding Codespaces secrets. |

You will select Wi-Fi on the Cardputer. It is not part of this configuration.

Generate the private preset and build:

```powershell
& $IdfPython -B tools/configure.py --config .local/device.json
& .\tools\build.ps1 -Python $IdfPython -BuildPath .local/user-firmware -ExtraSdkconfigDefaults @('firmware/sdkconfig.daily-use', '.local/private-access/sdkconfig.defaults')
```

Configuration reports success without printing credential values. A successful
build creates `.local/user-firmware/cardputer_codespace_os.bin`, the bootloader,
partition table and flash instructions. No device connection is needed to build.

Keep your configuration, generated `access_preset_private.h`, build directory
and binaries private. Your built firmware contains your credentials. The
repository ignores these generated files; do not attach them to a public issue.
Values entered on the device are displayed in clear text, including passwords.

The default flash layout uses a 2 MiB application partition and separate NVS
storage. It is defined in `firmware/partitions.csv`; do not replace it with an
unrelated firmware's partition table.

The preset supplies access values only if none are already saved. Reflashing
does not replace access settings that are already saved on the Cardputer. If it
already has an access configuration, check it through the device's access settings.

## 5. Back up and install

With the Cardputer switched **OFF**, hold **G0**, connect the USB data cable,
then release **G0**. Open **Device Manager** from the Windows Start menu and
look under **Ports (COM & LPT)** for the port that appeared when you connected
the device. The bootloader port may differ from the normal firmware's USB
console port.
[M5Stack's Cardputer ADV download-mode instructions](https://docs.m5stack.com/en/core/Cardputer-Adv#learn)

Replace `COM_PORT` below with the detected port, for example `COM7`. First save
the full 8 MiB flash contents:

```powershell
& $IdfPython -m esptool --chip esp32s3 --port COM_PORT read_flash 0 0x800000 .local/cardputer-before.bin
```

Wait for a successful read. The backup must be 8,388,608 bytes. Keep it private:
it may contain Wi-Fi, access and calibration data.

Install the bootloader, partition table and application from the same build:

```powershell
& $IdfPython .tools/idf544/tools/idf.py -C firmware -B .local/user-firmware -p COM_PORT flash
```

Wait for the flash operation and verification to complete. Restart normally with
G0 released and the power switch ON. You should see the Cardputer's Home screen;
Linux opens later, after you choose Connect. Do not mix these files with Arduino
images or write an application alone over an unknown partition layout. Flashing the selected regions does not
guarantee a full-chip erase or a migration of older settings.

## 6. Open your first session

On Home, open **Manage > Network and access > Wi-Fi networks**. Scan, select
your network and enter its password. The device saves the profile after a
successful connection. Access settings should already contain the preset from
step 4 on a fresh installation.

Starting the Codespace and connecting to Linux are separate actions. Follow
[Open your first session](CONTROLLI.md#open-your-first-session) to check status,
start the Codespace if necessary and connect when its desktop is ready. The
first Connect without valid calibration offers the touch calibration procedure.
You can continue with the keyboard and touch disabled. Saving calibration returns
to Home; press Connect again.

Check keyboard and pointer input before opening applications. Use the
[controls guide](CONTROLLI.md) for Opt, audio, microphone, touch and local settings.
When finished, disconnect from the desktop and stop the Codespace. Verify that
GitHub shows it stopped so it does not keep consuming allowance.
