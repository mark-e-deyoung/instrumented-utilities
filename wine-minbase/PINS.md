# Pins — WineBot minimal-base spike (Foundry issue #63)

## Candidate chassis

| Item | Pin |
|---|---|
| Base image | `debian:forky-slim` by index digest `sha256:bb5ddb306e3f22778718ecf5a431d5238d01301ff307429a3f0ca9f3fbd0015c` (Docker Hub, read 2026-12-25) |
| Debian archive | snapshot.debian.org `20261225T083048Z` (suites forky, forky-updates — verified present) |
| Debian security | snapshot.debian.org `20261224T154318Z` (suite forky-security — verified present) |
| Wine package | `winehq-stable=11.0.0.0~forky-1` (wine-11.0), WineHQ official Debian **forky** repo — WoW64 build: `winehq-stable` depends only on `wine-stable (= 11.0.0.0~forky-1)`, a single amd64 package; no i386 split, no multiarch |
| `wine-stable` .deb | SHA-256 `e646269e68fd6ab77428f060cbf0ad14e67843eab08e594a92a642c13f5e8c50`, size 227435244 (live forky Packages index, 2026-12-25) |
| `winehq-stable` .deb | SHA-256 `ce54512d834f443c03d9bd1b81b4cf0cf180937e6e23fb2006e6862cdefcf4d4` (same index) |
| WineHQ signing key | fingerprint `D43F640145369C51D786DDEA76F1A20FF987672F`, verified in-image before the repo is trusted (KingCOM / #59 pattern) |
| Winetricks | tag `20260125` script, SHA-256 `431f82fc74000e6c864409f1d8fb495d696c03928808e3e8acffc45179312a7b` (same pin as WineBot base) |
| Runtime tool set | exactly WineBot base's list (cabextract; xvfb, xauth, xdotool, wmctrl, xinput; the eight libx*/libvulkan1 libraries; fonts-liberation; imagemagick, x11-utils, procps, ffmpeg; ca-certificates, curl, gosu, unzip; python3, python3-pip, gdb), resolved against the snapshot above; per-package versions land in the run artifact's `packages.txt` |

## Deliberate differences from WineBot's current base

- Debian stock `wine`/`wine64`/`wine32` (Wine 10.0) + the whole i386 multiarch tree → WineHQ WoW64 11.0, amd64 only.
- WineBot's two floating `apt-get upgrade` passes against live trixie → dated snapshot pins, no upgrade pass.
- Components `contrib non-free non-free-firmware` → `main` only (nothing in the used set needs them; cabextract and ffmpeg are main).
- `gnupg`: build-time only (key check), purged in the same layer.
- Docs, man pages and locales stripped in the install layer.
- The pre-warm stage is mirrored (Xvfb + `wineboot -u` + WineBot's `install-theme.sh` verbatim + the same two X11 Driver registry values), so the final images are stage-for-stage comparable.

## Probe stage (harness only, not part of the chassis)

Reuses the #59 harness unchanged: `wine/probe.py`, `wine/run_probe.sh`, `wine/uia_client.c`; Windows Python 3.12.10 installer SHA-256 `67b5635e80ea51072b87941312d00ec8927c4db9ba18938f7ad2d27b328b95fb`; VC++ redist SHA-256 `cc0ff0eb1dc3f5188ae6300faef32bf5beeba4bdd6e8e445a9184072096b713b`; `pywinauto==0.6.9`. Only harness addition: `gcc-mingw-w64-x86-64` from the pinned snapshot (compiles `uia_client.c`, as in #59).

## Baseline

WineBot's current base, copied verbatim (see `baseline/README.md`): `docker/base.Dockerfile` and `scripts/setup/install-theme.sh` from `SemperSupra/WineBot` @ main `68419d0e5a3bf72c7c834f31154a9f201c8e11c4`. Its own internal pin is `debian@sha256:cedb1ef40439206b673ee8b33a46a03a0c9fa90bf3732f54704f99cb061d2c5a` (trixie slim); its Wine is whatever Debian trixie's stock `wine` package yields (10.0 at census time), and it upgrades against live trixie at build time — that float is part of the baseline being measured, not something this spike introduces or fixes.

Runner: GitHub Actions `ubuntu-24.04`, workflow_dispatch only.
