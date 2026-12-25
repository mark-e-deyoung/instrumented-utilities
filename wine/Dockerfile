# Wine 11+ UIA measurement image.
# Subject: WineHQ official winehq-stable, exact-pinned below, installed with
# the WineHQ signing-key fingerprint check used by the KingCOM lane
# (SemperSupra/kingcom, winebot-11/Dockerfile). Measurement only.
FROM debian:trixie-slim

ENV DEBIAN_FRONTEND=noninteractive
ARG WINEHQ_STABLE_VERSION=11.0.0.0~trixie-1
ARG PYTHON_INSTALLER_URL=https://www.python.org/ftp/python/3.12.10/python-3.12.10-amd64.exe
ARG PYTHON_INSTALLER_SHA256=67b5635e80ea51072b87941312d00ec8927c4db9ba18938f7ad2d27b328b95fb

RUN set -eu; \
    apt-get update; \
    apt-get install -y --no-install-recommends ca-certificates curl gnupg xvfb procps; \
    dpkg --add-architecture i386; \
    curl -fsSL https://dl.winehq.org/wine-builds/winehq.key -o /tmp/winehq.key; \
    test "$(gpg --show-keys --with-colons /tmp/winehq.key | awk -F: '$1=="fpr" {print $10; exit}')" = D43F640145369C51D786DDEA76F1A20FF987672F; \
    gpg --dearmor -o /usr/share/keyrings/winehq-archive.gpg /tmp/winehq.key; \
    printf '%s\n' 'deb [arch=amd64,i386 signed-by=/usr/share/keyrings/winehq-archive.gpg] https://dl.winehq.org/wine-builds/debian/ trixie main' > /etc/apt/sources.list.d/winehq.list; \
    apt-get update; \
    apt-get install -y --install-recommends "winehq-stable=$WINEHQ_STABLE_VERSION"; \
    wine --version | grep -E '^wine-11\.0($|[^0-9])'; \
    mkdir -p /opt/probe; \
    curl -fsSL "$PYTHON_INSTALLER_URL" -o /opt/probe/python-installer.exe; \
    echo "$PYTHON_INSTALLER_SHA256  /opt/probe/python-installer.exe" | sha256sum -c -; \
    rm -rf /var/lib/apt/lists/* /tmp/winehq.key

COPY probe.py run_probe.sh /opt/probe/
