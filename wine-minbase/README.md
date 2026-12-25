# wine-minbase — minimal-base spike for WineBot 11+

Foundry programme #57, workstream issue **#63**. Predecessor measurement: #59
(`wine/` in this repo).

**Question:** is `debian:forky-slim` + WineHQ's forky suite (WoW64 Wine 11) a
viable minimal chassis for WineBot 11+, measured against WineBot's current
base?

**Method** (`.github/workflows/wine-minbase-spike.yml`, dispatch-only):

1. `baseline/` — WineBot's current base build context, copied verbatim from
   `SemperSupra/WineBot` @ `68419d0e` — built and measured as-is.
2. `Dockerfile` target `final` — the candidate: forky-slim by digest, Debian
   pinned to a dated snapshot.debian.org snapshot, WineHQ forky
   `winehq-stable=11.0.0.0~forky-1` (WoW64, no i386), `--no-install-recommends`,
   docs/locales stripped, WineBot's runtime tool set mirrored, prefix pre-warm
   mirrored. Built and measured identically (`measure.sh` runs inside both
   images: `wine --version`, package counts by architecture, full package
   list; image size from the host).
3. `Dockerfile` target `probe` — candidate + the #59 UIA probe harness reused
   unchanged (`wine/probe.py`, `wine/run_probe.sh`, `wine/uia_client.c`), run
   against the candidate. Equivalence target = #59's trixie-subject verdicts:
   typelib-identity init failure, direct-COM runtime PASS, traversal
   E_NOTIMPL/NULL. Any difference is a finding.

Results and the proposed WineBot `base.Dockerfile` change (a proposal for the
WineBot lane — this spike does not modify WineBot) are recorded on Foundry
issue #63. Pins: `PINS.md`.
