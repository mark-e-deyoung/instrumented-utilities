# Wine 11+ UIA measurement (Phase 3)

Measurement only — no Wine source build, no carried patches.

Answers one question with probe output, not version-number optimism:
**does UI Automation work on Wine 11+?** The Wine 10.0 record
(`SemperSupra/WineBot`, `docs/windows-automation-tools.md`) says pywinauto's
`uia` backend fails during comtypes/UIA typelib initialization on
wine-10.0 (Debian repack). That evidence is Wine-10 only; this directory is
its direct counterpart on Wine 11.

## Subject

WineHQ official `winehq-stable` for Debian trixie, exact package version
pinned in `Dockerfile` and `PINS.md`, installed with the WineHQ signing-key
fingerprint check used by the KingCOM lane (`SemperSupra/kingcom`,
`winebot-11/Dockerfile`). Venue: GitHub Actions `ubuntu-24.04`, Docker,
`workflow_dispatch` only.

## Probe layers (`probe.py`, run under Windows Python inside Wine)

| Layer | Operation |
|---|---|
| L0 | `comtypes.client.GetModule("UIAutomationCore.dll")` — the documented Wine-10 failure point |
| L1 | pywinauto `Desktop(backend="uia")` initialization |
| L2 | UIA census of the desktop root (elements / named / max depth) |
| L3 | UIA census of Wine Notepad (substantive app window) |
| L4 | Set-value on Notepad's Edit element via ValuePattern, with readback |

Each layer records PASS/FAIL independently, with verbatim errors, so a
failure localizes instead of masking the layers below it.

Run 3 localized the pywinauto failure completely: Wine 11's
`UIAutomationCore.dll` registers a Wine-private typelib
(`UIA_wine_private`, libid `{8A9CA8EB-…}`) instead of the Windows client
typelib (`UIAutomationClient`, libid `{944DE083-…}`), so no
typelib-driven client can bind. The probe therefore also carries a
direct-COM series (`uia_client.c`, the **L6** layers in
`uia-client.json`): a C client compiled against mingw-w64's
UIAutomationClient headers that measures Wine's UIA **runtime**
independently of the typelib identity. Its verdict (runs 5–7): the
object layer works — `CUIAutomation` creation, root element,
`ElementFromHandle`, `GetFocusedElement`, per-element properties — but
tree traversal does not: both tree walkers return `E_NOTIMPL` and
`FindAll` returns S_OK with a NULL array, so no subtree census or
pattern action is reachable on Wine 11.0. Full report:
`SemperSupra/windows-package-foundry-private` issue #59.

Owning record: `SemperSupra/windows-package-foundry-private` issue #59
(Instrumented Utilities Programme, #57).
