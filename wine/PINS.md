# Pins — Wine 11+ UIA measurement (Phase 3)

| Item | Pin |
|---|---|
| Wine package | `winehq-stable=11.0.0.0~trixie-1` (wine-11.0), WineHQ official Debian trixie repo — the only 11.x in that repo's index at pin time (2026-12-25) |
| WineHQ signing key | fingerprint `D43F640145369C51D786DDEA76F1A20FF987672F`, verified in-image before the repo is trusted (same check as `SemperSupra/kingcom` `winebot-11/Dockerfile`) |
| Windows Python | 3.12.10 amd64, `https://www.python.org/ftp/python/3.12.10/python-3.12.10-amd64.exe` |
| Python installer SHA-256 | `67b5635e80ea51072b87941312d00ec8927c4db9ba18938f7ad2d27b328b95fb` (computed from the artifact downloaded from python.org, 2026-12-25; verified in-image at build) |
| pywinauto | `pywinauto==0.6.9` (PyPI latest stable at pin time); the resolved dependency closure is recorded per run in the artifact's `pip-freeze.txt` |
| Base image | `debian:trixie-slim` (substrate only; the measured subject is the Wine package above, exact-pinned) |
| Runner | GitHub Actions `ubuntu-24.04`, workflow_dispatch only |

Nothing is pushed to any upstream or external provider. Results are
recorded in `SemperSupra/windows-package-foundry-private` issue #59.
