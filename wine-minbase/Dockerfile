# WineBot minimal-base spike — candidate chassis.
#
# Question (Foundry issue #63): is debian forky-slim + WineHQ's forky suite
# (WoW64 Wine 11) a viable minimal chassis for WineBot 11+, measured against
# WineBot's current base (SemperSupra/WineBot docker/base.Dockerfile)?
#
# Design rules: everything pinned (base digest, dated Debian snapshot, exact
# WineHQ package version, winetricks hash); --no-install-recommends; NO i386
# multiarch (the forky WineHQ build is WoW64: one amd64 package set); docs /
# locales / man pages stripped; the runtime tool set mirrors WineBot's base
# list exactly, so functional parity is by construction and the comparison
# isolates the chassis (base distro + Wine source + arch layout).
#
# Build context is the repository root (the probe stage copies the #59
# harness from wine/). Targets: final (the candidate chassis, comparable to
# WineBot's final base stage) and probe (final + the #59 UIA probe harness).
ARG FORKY_SLIM_DIGEST=sha256:bb5ddb306e3f22778718ecf5a431d5238d01301ff307429a3f0ca9f3fbd0015c

FROM debian@${FORKY_SLIM_DIGEST} AS chassis-system
ENV DEBIAN_FRONTEND=noninteractive
ARG SNAPSHOT_DEBIAN=20261225T083048Z
ARG SNAPSHOT_SECURITY=20261224T154318Z
ARG WINEHQ_STABLE_VERSION=11.0.0.0~forky-1
ARG WINETRICKS_SHA256=431f82fc74000e6c864409f1d8fb495d696c03928808e3e8acffc45179312a7b

# 1. Pin Debian to the dated snapshot, add WineHQ (forky, WoW64), install.
#    gnupg is build-time only (WineHQ key fingerprint check, KingCOM pattern)
#    and is purged in this same layer.
RUN set -eu; \
    for f in /etc/apt/sources.d/debian.sources /etc/apt/sources.list; do \
      if [ -f "$f" ]; then \
        sed -i \
          -e "s|https\?://deb.debian.org/debian-security|https://snapshot.debian.org/archive/debian-security/${SNAPSHOT_SECURITY}|g" \
          -e "s|https\?://security.debian.org/debian-security|https://snapshot.debian.org/archive/debian-security/${SNAPSHOT_SECURITY}|g" \
          -e "s|https\?://deb.debian.org/debian|https://snapshot.debian.org/archive/debian/${SNAPSHOT_DEBIAN}|g" \
          "$f"; \
      fi; \
    done; \
    printf 'Acquire::Check-Valid-Until "false";\n' > /etc/apt/apt.conf.d/99-snapshot; \
    apt-get update; \
    apt-get install -y --no-install-recommends ca-certificates curl gnupg; \
    curl -fsSL https://dl.winehq.org/wine-builds/winehq.key -o /tmp/winehq.key; \
    test "$(gpg --show-keys --with-colons /tmp/winehq.key | awk -F: '$1=="fpr" {print $10; exit}')" = D43F640145369C51D786DDEA76F1A20FF987672F; \
    gpg --dearmor -o /usr/share/keyrings/winehq-archive.gpg /tmp/winehq.key; \
    printf '%s\n' 'deb [arch=amd64 signed-by=/usr/share/keyrings/winehq-archive.gpg] https://dl.winehq.org/wine-builds/debian/ forky main' > /etc/apt/sources.list.d/winehq.list; \
    apt-get purge -y gnupg; apt-get autoremove -y --purge; \
    apt-get update; \
    apt-get install -y --no-install-recommends \
        "winehq-stable=$WINEHQ_STABLE_VERSION" \
        cabextract \
        xvfb xauth xdotool wmctrl xinput \
        libxcomposite1 libxinerama1 libxrandr2 libxrender1 libxcursor1 libxi6 libxtst6 libxfixes3 libvulkan1 \
        fonts-liberation \
        imagemagick x11-utils procps ffmpeg \
        ca-certificates curl gosu unzip \
        python3 python3-pip gdb; \
    wine --version | grep -E '^wine-11\.0($|[^0-9])'; \
    curl -sL -o /usr/local/bin/winetricks https://raw.githubusercontent.com/Winetricks/winetricks/20260125/src/winetricks; \
    echo "$WINETRICKS_SHA256  /usr/local/bin/winetricks" | sha256sum -c -; \
    chmod +x /usr/local/bin/winetricks; \
    apt-get clean; \
    rm -rf /var/lib/apt/lists/* /usr/share/doc/* /usr/share/man/* /usr/share/locale/* /tmp/winehq.key; \
    mkdir -p /tmp/.X11-unix && chmod 1777 /tmp/.X11-unix

# 2. User setup (mirrors WineBot base).
RUN id -u winebot >/dev/null 2>&1 || useradd -m -u 1000 -s /bin/bash winebot \
    && mkdir -p /wineprefix /apps /automation /api /opt/winebot \
    && chmod 777 /wineprefix \
    && chown -R winebot:winebot /apps /automation /api /opt/winebot

# 3. Prefix warming (mirrors WineBot base, incl. its theme script verbatim;
#    waits BOUNDED with the KingCOM winebot-11 pattern after attempt 1 hung:
#    wineboot's boot-event wait timed out at 300 s in this image and the
#    verbatim unbounded `wineserver -w` then waited forever — see #63).
FROM chassis-system AS prefix-warmer
USER winebot
ENV WINEPREFIX=/opt/winebot/prefix-template
COPY --chown=winebot:winebot wine-minbase/install-theme.sh /scripts/setup/install-theme.sh
RUN chmod +x /scripts/setup/install-theme.sh \
    && mkdir -p /opt/winebot/prefix-template \
    && Xvfb :95 -screen 0 1280x720x24 >/dev/null 2>&1 & XVFB_PID=$! \
    && export DISPLAY=:95 WINEDEBUG=-all WINEDLLOVERRIDES='mscoree,mshtml=' \
    && timeout 300 wineboot -u \
    && { timeout 60 wineserver -w || { wineserver -k; sleep 2; }; } \
    && /scripts/setup/install-theme.sh \
    && timeout 60 wine reg add "HKEY_CURRENT_USER\\Software\\Wine\\X11 Driver" /v UseXInput2 /t REG_SZ /d "N" /f \
    && timeout 60 wine reg add "HKEY_CURRENT_USER\\Software\\Wine\\X11 Driver" /v Managed /t REG_SZ /d "Y" /f \
    && wineserver -k \
    && sleep 5 \
    && kill $XVFB_PID || true \
    && rm -rf /tmp/.X95-lock /tmp/.X11-unix/X95 \
    && test -f "$WINEPREFIX/system.reg"

# 4. Final candidate chassis (comparable to WineBot's final base stage).
FROM chassis-system AS final
COPY --from=prefix-warmer --chown=winebot:winebot /opt/winebot/prefix-template /opt/winebot/prefix-template

# 5. Probe stage: final + the #59 UIA measurement harness, reused unchanged
#    (wine/probe.py, wine/run_probe.sh, wine/uia_client.c and the #59
#    installer pins), so verdicts are directly comparable to the trixie
#    subject. Harness-only additions: mingw compiler for uia_client.c.
FROM final AS probe
USER root
ARG PYTHON_INSTALLER_URL=https://www.python.org/ftp/python/3.12.10/python-3.12.10-amd64.exe
ARG PYTHON_INSTALLER_SHA256=67b5635e80ea51072b87941312d00ec8927c4db9ba18938f7ad2d27b328b95fb
ARG VCREDIST_URL=https://download.visualstudio.microsoft.com/download/pr/ced55bd0-7b56-4221-832d-ba87f2f40e8c/CC0FF0EB1DC3F5188AE6300FAEF32BF5BEEBA4BDD6E8E445A9184072096B713B/VC_redist.x64.exe
ARG VCREDIST_SHA256=cc0ff0eb1dc3f5188ae6300faef32bf5beeba4bdd6e8e445a9184072096b713b
RUN set -eu; \
    apt-get update; \
    apt-get install -y --no-install-recommends gcc-mingw-w64-x86-64; \
    mkdir -p /opt/probe; \
    curl -fsSL "$PYTHON_INSTALLER_URL" -o /opt/probe/python-installer.exe; \
    echo "$PYTHON_INSTALLER_SHA256  /opt/probe/python-installer.exe" | sha256sum -c -; \
    curl -fsSL "$VCREDIST_URL" -o /opt/probe/vc_redist.x64.exe; \
    echo "$VCREDIST_SHA256  /opt/probe/vc_redist.x64.exe" | sha256sum -c -; \
    rm -rf /var/lib/apt/lists/*
COPY wine/probe.py wine/run_probe.sh wine/uia_client.c /opt/probe/
