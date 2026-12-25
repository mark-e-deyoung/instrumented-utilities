# x11vnc — instrumented (Phase 2a)

Carried-patch build of pinned x11vnc 0.9.16 emitting the programme's
common event envelope (`instrumented-utilities/event/v1`) via the shared
collector in `common/event_collector.py`.

## What the patch senses

- `src/pointer.c` (`pointer_event`, after XTest injection via
  `update_x11_pointer_position`/`update_x11_pointer_mask`): `input.pointer`
  with button mask / x / y and `result: "injected"`. In view-only mode the
  existing early return emits `protector.input_refused` (`read_only`).
- `src/keyboard.c` (`keyboard`, after `XTestFakeKeyEvent`): `input.key`
  with keysym / down and `result: "injected"` (emitted on both the direct
  XTest path and the default modifier-tweak path, which also injects via
  XTest); view-only early return
  emits `protector.input_refused` (`read_only`).
- `src/scan.c` (`scan_for_updates`, after all `scan_display()` passes and
  the XDamage tile pickup for that pass, immediately before
  `nap_set()`): one `fb.region_update` per pass with changes — pass
  sequence number, `tile_count` for the pass, and the union bounding box
  (pixel coords) computed from the final `tile_has_diff[]` set
  (tile grid 32x32). The record therefore means: the region stream
  x11vnc's own differencing computed for that scan pass.
- `src/connections.c` (`new_client` / `client_gone`, the functions
  x11vnc registers as LibVNCServer's newClientHook / clientGoneHook):
  `session.connect` / `session.disconnect` with peer host and view-only
  state.

Emission is via `src/iu_emit.c`/`iu_emit.h` (added by the patch): core
records as single-line JSON to the Unix stream socket named by
`IU_EVENT_SOCK`, non-blocking, failures counted not fatal. If the sink
is unreachable, a message is logged to stderr. The collector wraps core
records in the envelope and computes the SHA-256 hash chain.

## Proof

`.github/workflows/vnc-x11vnc.yml` (workflow_dispatch only) builds the
patched server on a public runner, runs it against Xvfb, drives a known
rectangle + input sequence (`drive.py`), exercises a view-only run for
the refusal event, and uploads one artifact `vnc-x11vnc-proof` with the
JSONL event log, screenshot, build log tail, provenance, and the
per-assertion verdicts from `verify.py`.
