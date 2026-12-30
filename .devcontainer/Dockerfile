FROM mcr.microsoft.com/vscode/devcontainers/universal@sha256:7d644a3e845e78e2175c9c265a383436c93ab740e77947bbcaff9592e39f7205

USER root
COPY host/linux-packages.json host/csos_host/package_set.py /tmp/csos-baseline/
COPY .devcontainer/install-desktop-extras.sh /tmp/csos-baseline/install-desktop-extras.sh
RUN python3 /tmp/csos-baseline/package_set.py --manifest /tmp/csos-baseline/linux-packages.json > /tmp/csos-baseline/packages.list \
    && apt-get update \
    && DEBIAN_FRONTEND=noninteractive xargs -r apt-get install -y --no-install-recommends < /tmp/csos-baseline/packages.list \
    && bash /tmp/csos-baseline/install-desktop-extras.sh \
    && install -d /usr/local/share/cardputer-codespace-os \
    && cp /tmp/csos-baseline/linux-packages.json /usr/local/share/cardputer-codespace-os/linux-packages.json \
    && dpkg-query -W -f='${binary:Package}\t${Version}\t${db:Status-Status}\n' > /usr/local/share/cardputer-codespace-os/dpkg-packages.tsv \
    && rm -rf /var/lib/apt/lists/* /tmp/csos-baseline
USER codespace
