#!/usr/bin/env bash
set -euo pipefail

repo=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
packages_file=$(mktemp)
trap 'rm -f -- "$packages_file"' EXIT
python3 "$repo/host/csos_host/package_set.py" \
    --manifest "$repo/host/linux-packages.json" --group applications > "$packages_file"
mapfile -t packages < "$packages_file"
sudo apt-get update
sudo apt-get install --no-install-recommends "${packages[@]}"
