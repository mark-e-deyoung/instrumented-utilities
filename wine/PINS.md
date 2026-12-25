# Pins — Wine 11+ UIA measurement (Phase 3)

| Item | Pin |
|---|---|
| Wine package | `winehq-stable=11.0.0.0~trixie-1` (wine-11.0), WineHQ official Debian trixie repo — the only 11.x in that repo's index at pin time (2026-12-25) |
| WineHQ signing key | fingerprint `D43F640145369C51D786DDEA76F1A20FF987672F`, verified in-image before the repo is trusted (same check as `SemperSupra/kingcom` `winebot-11/Dockerfile`) |
| Windows Python | 3.12.10 amd64, `https://www.python.org/ftp/python/3.12.10/python-3.12.10-amd64.exe` |
| Python installer SHA-256 | `67b5635e80ea51072b87941312d00ec8927c4db9ba18938f7ad2d27b328b95fb` (computed from the artifact downloaded from python.org, 2026-12-25; verified in-image at build) |
| VC++ redistributable | VC_redist.x64 (VS 2022), Microsoft direct URL with the SHA-256 embedded in the path; SHA-256 `cc0ff0eb1dc3f5188ae6300faef32bf5beeba4bdd6e8e445a9184072096b713b` computed from the downloaded artifact 2026-12-25 and verified in-image. Present because pywin32's `win32ui` needs `mfc140u.dll`, which a stock Wine prefix lacks (run 1 harness fix) |
| pywinauto | `pywinauto==0.6.9` (PyPI latest stable at pin time); the resolved dependency closure is recorded per run in the artifact's `pip-freeze.txt` |
| UIA runtime client | `wine/uia_client.c`, compiled in-image with Debian trixie's `gcc-mingw-w64-x86-64` (exact version recorded per run in `versions.txt`); mingw-w64's `UIAutomationClient` headers are an independent transcription of the Windows SDK contract, so the direct-COM L6 series uses no Wine typelib |
| Base image | `debian:trixie-slim` (substrate only; the measured subject is the Wine package above, exact-pinned) |
| Runner | GitHub Actions `ubuntu-24.04`, workflow_dispatch only |

Nothing is pushed to any upstream or external provider. Results are
recorded in `SemperSupra/windows-package-foundry-private` issue #59.
