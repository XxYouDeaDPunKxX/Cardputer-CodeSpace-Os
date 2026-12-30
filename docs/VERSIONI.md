# Versions and updates

Use the firmware, host and desktop recipe from the same source version. Keep
that commit or release tag when reporting a problem. The protocol is CS OS 1;
Bluetooth is not included in this publication.

## What an update preserves

Device calibration, Wi-Fi, access and preferences are stored separately from
the application. Linux desktop files and preferences live in the persistent
`/workspaces/.cardputer-codespace-os/home` directory. Back up these data before
an update; a source snapshot is not a backup of your private installation.

The first-install access preset does not overwrite existing access records.
Review saved device access values when changing credentials or Codespace, and
rebuild for a changed WSS hostname. See [Configuration](CONFIGURATION.md).

The previous Arduino/CXL firmware and server are a different pair. Do not mix
them with this version: their saved Wi-Fi, access and calibration data are not
automatically converted. Back up first, then use [Setup](SETUP.md) to configure
the new installation.

An installation with different record formats, wiring, bootloader or partition
layout needs a compatibility check. There is no automatic conversion of
unrelated firmware's stored settings.

## Update the Linux host

Disconnect the desktop before replacing server code. Use the same source
version you will use for the firmware. From the repository root in the
Codespace terminal, locate and stop this installation's Supervisor:

```bash
CSOS_RUN="$(PYTHONPATH=host python3.12 -B -c "from csos_host.host_paths import select; print(select('/workspaces/.cardputer-codespace-os').run)")"
supervisorctl -c "$CSOS_RUN/supervisord.conf" shutdown
```

Wait until Supervisor and the services it manages have stopped. Before the next
commands, update the source checkout to the same commit you will build on your
PC. Save any local changes before switching versions. These commands install
and start the server from the files currently in that checkout:

```bash
PYTHONPATH=host python3.12 -B -m csos_host.bootstrap create --source . --state /workspaces/.cardputer-codespace-os
PYTHONPATH=host python3.12 -B -m csos_host.bootstrap start --source . --state /workspaces/.cardputer-codespace-os
```

The `create` command installs a checked copy of the server and keeps your saved
configuration. The `start` command checks that copy before starting its services.
If old processes are still running, or installed files no longer match their
recorded version, startup stops with an error. Keep its saved process records
and installed files intact while investigating. Resolve the cause using
[Troubleshooting](TROUBLESHOOTING.md).

A source update does not install new system packages from a changed Dockerfile.
When the container recipe changes, back up persistent data and use the
Codespaces rebuild command. A rebuild recreates the managed Linux baseline;
applications installed manually outside that recipe need their own handling.

## Update firmware without resetting device data

Start with a full 8 MiB backup using [Setup](SETUP.md#5-back-up-and-install).
Verify the device identity and its actual partition table. The project's table
is `firmware/partitions.csv`: NVS at 0x9000, PHY at 0xf000 and a 2 MiB factory
application at 0x10000.

From the same PowerShell terminal used for the build, read the installed table:

```powershell
& $IdfPython -m esptool --chip esp32s3 --port COM_PORT read_flash 0x8000 0x1000 .local/device-partition-table.bin
& $IdfPython .tools/idf544/components/partition_table/gen_esp32part.py .local/device-partition-table.bin
& $IdfPython .tools/idf544/components/partition_table/gen_esp32part.py .local/user-firmware/partition_table/partition-table.bin
```

Use a new private backup filename on each update. Do not continue if a read
fails. If the installed layout differs, or compatibility is uncertain, keep the
backup and resolve that difference before writing. A successful build alone
does not establish compatibility with the connected device.

With the matching layout and compatible settings formats established, write
only the new application:

```powershell
& $IdfPython -m esptool --chip esp32s3 --port COM_PORT write_flash --flash_size keep 0x10000 .local/user-firmware/cardputer_codespace_os.bin
```

Wait for successful writing and hash verification. Restart normally without
G0, then check saved settings, desktop connection and normal controls. This
command does not write the bootloader, partition table or NVS; do not substitute
an erase command. Never share the configured binary or backup.

## Reproduce or report a version

Record `git rev-parse HEAD`, the build profile, tool versions, hardware/wiring
and the matching Linux source. Share sanitized symptoms and error text. Keep
private access presets, full captures and backups out of public reports.
