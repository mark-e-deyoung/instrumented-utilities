# Results — WineBot minimal-base spike (Foundry issue #63)

Runs: attempt 1 = Actions run `51788381465` (baseline measured; candidate
build hung — diagnosed below), attempt 2 = run `51803389956` (both jobs
green). All numbers are from those runs' artifacts
(`wine-minbase-baseline`, `wine-minbase-candidate`, `wine-minbase-uia-proof`).

## Comparison

| Metric | Baseline — WineBot current base | Candidate — forky-slim + WineHQ 11 |
|---|---|---|
| Base image | `debian@sha256:cedb1ef4…` (trixie-slim, WineBot's pin) | `debian@sha256:bb5ddb30…` (forky-slim) |
| Debian source | live trixie + two floating `apt-get upgrade` passes | snapshot.debian.org `20261225T083048Z` / security `20261224T154318Z` |
| Wine | `10.0~repack-6` (Debian stock, split `wine`/`wine64`/`wine32`/`libwine`) | `11.0.0.0~forky-1` (WineHQ WoW64: `winehq-stable` + single `wine-stable`) |
| Foreign architectures | i386 enabled | **none** |
| Total packages | 570 | **433** (−137, −24%) |
| i386 packages | 175 | **0** |
| Image size (docker inspect) | 3,727,722,721 B | 3,869,335,778 B (**+141.6 MB, +3.8%**) |
| Wine payload (dpkg Installed-Size) | libwine amd64 725 MiB + libwine i386 609 MiB = 1,334 MiB | wine-stable 1,464 MiB |

**Read the size line honestly:** the candidate is *not* smaller. The WoW64
`wine-stable` package carries ~130 MiB more Wine payload than Debian's two
repacked `libwine` halves combined, and forky's library generations run
slightly larger (e.g. libllvm22 144 MiB vs libllvm19 124 MiB) — together they
outweigh the eliminated i386 closure and the docs/locale stripping. What the
chassis actually buys is architectural: no second architecture to track
(175 i386 packages → 0), one Wine package instead of a split pair, Wine 11
instead of 10, and every input pinned (base digest + dated snapshot + exact
Wine version + recorded .deb hashes) where the current base floats on live
trixie and two upgrade passes.

## Behavioural equivalence (candidate vs the #59 trixie subject)

The #59 probe suite (`wine/probe.py`, `wine/uia_client.c`, `wine/run_probe.sh`)
ran unchanged against the candidate image. **Every comparable verdict
matches:**

| Layer | #59 (trixie WineHQ 11.0) | Candidate (forky WoW64 11.0) |
|---|---|---|
| wineboot prefix init | exit 0 | exit 0 |
| App launch (Wine Notepad) | window found | window found |
| ElementFromHandle | "Untitled - Notepad", type 50032 | identical |
| comtypes bare-name typelib | FAIL (AssertionError) | FAIL (AssertionError) |
| Full-path typelib identity | generates `UIA_wine_private` | generates `UIA_wine_private` |
| pywinauto uia init | FAIL | FAIL (same root) |
| Direct-COM root element / focus | PASS | PASS |
| ControlView/RawView walkers | E_NOTIMPL, null | E_NOTIMPL (0x80004001), null |
| FindAll (children/descendants) | S_OK + NULL array | S_OK + NULL array |
| Census / set-value layers | NOT_RUN (unreachable) | NOT_RUN (unreachable) |

No behavioural difference is attributable to the chassis. Provider-side UIA
pattern support remains UNMEASURED, exactly as in #59.

## Attempt 1 failure — diagnosed to the layer

The candidate's chassis-system stage built cleanly in ~1 minute. The build
then hung for ~2 hours in the **prefix-warmer** stage, whose script is
WineBot's verbatim pattern: wineboot logged OLE/RpcSs errors at 0.19 s,
`run_wineboot` reported **boot event wait timed out** at 300 s, and the
**unbounded `wineserver -w`** waited forever. Attempt 2 bounded the waits
(KingCOM pattern: `timeout` + `wineserver -k` fallback + `system.reg`
assertion) and set the #59/KingCOM boot environment
(`WINEDEBUG=-all`, `WINEDLLOVERRIDES='mscoree,mshtml='`); the warmer then
completed in ~32 s. The log cannot separate which of the two changes was
decisive, but the structural defect is independent of the trigger: the
current base's warmer has no bound on any wait, so one bad boot wedges its
build indefinitely.

## Verdict

**Viable.** forky-slim + WineHQ forky (WoW64) is a sound WineBot 11+ chassis:
functionally identical tool set, behaviourally identical Wine, no multiarch,
fully pinned. It is not a size reduction. The exact proposed change to
WineBot's `docker/base.Dockerfile` is recorded as a proposal on Foundry
issue #63; WineBot itself was not modified.
