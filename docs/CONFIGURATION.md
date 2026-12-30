# Configuration and saved data

Follow [Setup](SETUP.md) for a new installation. This page explains which
settings live on the Cardputer, which live on Linux, and how to change them.

## Access settings on the Cardputer

`config/device.example.json` has six placeholders. Copy it to the ignored
`.local/device.json`, enter your own values, then run `tools/configure.py` as
shown in Setup. The generated preset supplies access values only if none are
already saved on the Cardputer. It does not replace existing saved settings.

| Setting | Where it is used |
| --- | --- |
| Codespace name | GitHub status/start/stop operations and endpoint matching. |
| WSS hostname | Compiled into the firmware; rebuild when changing Codespace. |
| GitHub token | Codespace management and private forwarded-port access. |
| Bridge username/password | Authentication at the WebSocket bridge. |
| Desktop PIN | Authentication at the paired desktop server. |

Use **Manage > Network and access** before Linux. During Linux, hold Opt for one
second, then open **Tools > Network and access**. Choose **GitHub access** for
the Codespace name and token, **Remote service access** for the bridge username
and password, or **Desktop access** for the PIN. A Codespace name change also
requires rebuilding for its new WSS hostname; the menu cannot change that
compiled connection address.

Wi-Fi is selected on the device from scan results. A network is saved after a
successful connection test. Passwords and other editor values are visible in
clear text on the device. Close the editor before sharing a device photograph.

## Device preferences

Calibration, Wi-Fi profiles, access settings and device preferences are saved
separately in the Cardputer's internal storage (NVS). Volume, microphone gain,
output gain, both brightness levels, video quality and FPS limit are saved. Microphone activation is explicit for each
session; temporary TFT blanking is not a saved power mode.

Changing firmware does not itself require recalibration. An application-only
update can retain data when the installed layout and record formats are
compatible. Read [Versions and updates](VERSIONI.md) before flashing. Keep full
flash backups private.

## Linux configuration

Persistent state lives under `/workspaces/.cardputer-codespace-os`. Its `home`
directory is the desktop user's home, including desktop files and application
preferences. Do not replace it with a development machine's home archive.

Codespaces secrets supply missing configuration during initial provisioning.
They do not overwrite existing configuration files on each start.

| File in the persistent state directory | Purpose |
| --- | --- |
| `bridge.json` | Bridge username and password. |
| `desktop.json` | Display, desktop PIN and optional server settings. |
| `github.json` | GitHub management token. |
| `exposure.json` | Managed private-port policy, Codespace name and token expiry. |

These are private JSON files with a `version` field. Preserve their existing
structure and unmodified fields. The host refuses symlinks, invalid records,
non-private state directories and configuration files accessible to other users.
The source validator is [provision.py](../host/csos_host/provision.py).

## Renew a token or change credentials

1. Disconnect the Cardputer desktop. In the Codespace terminal, stop the owned
   services using the [host update procedure](VERSIONI.md#update-the-linux-host).
2. Keep a private backup of the affected JSON files outside the source checkout.
   Open each affected file in the Codespace editor using its full path, for
   example `/workspaces/.cardputer-codespace-os/github.json`, and edit the existing
   values. Keep credentials out of terminal commands and shared screenshots.
3. For a new GitHub token, update `token` in `github.json`. In `exposure.json`,
   update `token_expires` to `YYYY-MM-DD` and keep `token_has_no_expiry` false.
   An explicitly non-expiring token instead uses JSON null for `token_expires`
   and true for `token_has_no_expiry`. Change `revision` to a short new policy
   label, such as `token-renewal-2`, so the service can identify the new settings.
   In JSON, write `true`, `false` and `null` without quotes; dates and tokens stay
   inside double quotes.
4. Preserve the existing permissions: 0700 for the state directory and 0600 for
   the four files. These allow only the Linux account running CS OS to access
   them. Use the start command in [Update the Linux host](VERSIONI.md#update-the-linux-host)
   to restart the services. It validates the saved configuration; resolve an
   error before retrying a connection.
5. Update the corresponding saved access value on the Cardputer. Keep matching
   bridge credentials and PIN on both sides. Renewing a token does not require
   rebuilding if the Codespace hostname stays the same.
6. Update the Codespaces secrets as well, so future provisioning uses the new
   values. Changing a secret alone does not replace the saved JSON record.

The [token requirements in Setup](SETUP.md#1-prepare-your-codespaces-secrets)
still apply. Stop the Codespace after these checks.

## Theme, applications and restarts

`desktop/profile.json` and the files under `desktop/` supply the managed XFCE
profile. The container recipe installs the declared applications. Startup
preserves the desktop home and user preferences; it does not import personal
browser profiles, recordings, documents or credentials from the maintainer.

Ordinary stop/start preserves installed applications and persistent files, while
open processes end. A rebuild recreates the container's managed packages and
retains the `/workspaces` data. To make an additional application survive future
rebuilds, add its installation to your own container recipe. See
[Reference configuration](SYSTEM.md) for the supplied applications.
