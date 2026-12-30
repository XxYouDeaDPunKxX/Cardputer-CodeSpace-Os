#!/usr/bin/env bash
set -euo pipefail

# Public upstream downloads for the applications retained on the reference desktop.
# No home snapshot, browser profile or locally retained package is imported.
if [[ $(dpkg --print-architecture) != amd64 ]]; then
  echo "The desktop application baseline requires Linux amd64." >&2
  exit 1
fi

destination=/opt/cardputer-codespace-os
temporary=$(mktemp -d)
trap 'rm -rf -- "$temporary"' EXIT
install -d "$destination" /usr/local/share/applications

curl --proto "=https" --proto-redir "=https" --fail --location --retry 3 \
  https://dl.google.com/linux/chrome/deb/pool/main/g/google-chrome-stable/google-chrome-stable_157.0.8103.38-1_amd64.deb \
  --output "$temporary/chrome.deb"
printf '%s  %s\n' a62b277dc03da2cff50cc04589deb66f6875be339c066d46adb49b49eedb629d "$temporary/chrome.deb" | sha256sum --check --status
DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends "$temporary/chrome.deb"

curl --proto "=https" --proto-redir "=https" --fail --location --retry 3 \
  https://github.com/pencil2d/pencil/releases/download/v0.7.2/pencil2d-linux-amd64-v0.7.2.AppImage \
  --output "$destination/Pencil2D-0.7.2.AppImage"
printf '%s  %s\n' 4034b036258b6a13d4540911ebce085f31ee18a9dacf438845ac71998d42ff91 "$destination/Pencil2D-0.7.2.AppImage" | sha256sum --check --status
chmod 0755 "$destination/Pencil2D-0.7.2.AppImage"
# Extract once at image build time; a Codespace need not expose /dev/fuse.
install -d "$destination/pencil2d"
(cd "$destination/pencil2d" && ../Pencil2D-0.7.2.AppImage --appimage-extract > /dev/null)
rm -- "$destination/Pencil2D-0.7.2.AppImage"

python3.12 -m venv "$destination/jupyterlab"
"$destination/jupyterlab/bin/python" -m pip install --disable-pip-version-check 'jupyterlab==4.6.4'

cat > /usr/local/share/applications/pencil2d.desktop <<'ENTRY'
[Desktop Entry]
Type=Application
Name=Pencil2D
Exec=/opt/cardputer-codespace-os/pencil2d/squashfs-root/AppRun
Icon=applications-graphics
Terminal=false
Categories=Graphics;2DGraphics;
ENTRY

cat > /usr/local/share/applications/jupyterlab.desktop <<'ENTRY'
[Desktop Entry]
Type=Application
Name=JupyterLab
Exec=/opt/cardputer-codespace-os/jupyterlab/bin/jupyter-lab %f
Icon=applications-development
Terminal=true
Categories=Development;Education;
ENTRY

# The existing desktop-home initializer copies /etc/skel only for a new home.
# Seed the reference browser choice without copying a personal browser profile.
python3.12 - <<'PYTHON'
import configparser
from pathlib import Path
path = Path('/etc/skel/.config/xfce4/helpers.rc')
config = configparser.ConfigParser(interpolation=None)
config.optionxform = str
if path.exists():
    config.read(path)
if not config.has_section('Configuration'):
    config.add_section('Configuration')
config.set('Configuration', 'WebBrowser', 'google-chrome')
path.parent.mkdir(parents=True, exist_ok=True)
with path.open('w', encoding='utf-8') as stream:
    config.write(stream, space_around_delimiters=False)
PYTHON
