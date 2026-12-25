# Instrumented AutoHotkey v1.1 (Phase 1)

Carried-patch build of AutoHotkey **v1.1.37.02** that emits a native
structured input trace (every synthesized input event as an
`instrumented-utilities/event/v1` core record, via the repo's shared
`common/event_collector.py`) and enforces the spec's protectors:
whole-call rate limiting, target allowlist, pause/resume/abort
control channel with per-command ACK, dead-man's-switch halt, and a
hash-pinned (TOFU) config. Spec: the programme's
`specs/ahk-instrumentation-spec.md`, owned by Foundry-private
issue #58.

Layout:

- `patches/autohotkey-1.1.37.02-iu.patch` — the entire carried patch:
  new `source/iu_trace.h` + `source/iu_trace.cpp`, four additive hook
  sites in `source/keyboard_mouse.cpp`, two file entries in
  `AutoHotkeyx.vcxproj`. Nothing else upstream is touched.
- `PINS.md` — pinned upstream source + hash.
- `proof/` — the runner proof: `drive.ahk` (drives Notepad through
  every send path plus the protector exercises), `control_driver.py`
  (control-channel counterpart), `run_proof.ps1` (orchestration),
  `verify.py` (verdict from the artifact alone).

Build + proof run as one workflow_dispatch-only workflow
(`.github/workflows/ahk-build.yml`) on a free public Windows runner.
The patch lives only in this repository; nothing is pushed upstream
or to any external provider (programme standing rule).
