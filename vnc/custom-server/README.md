# iu-vncserver — custom instrumented VNC server (Phase 2b)

Our own single-purpose VNC server, built per
`specs/vnc-instrumentation-spec.md` §2b (in the programme spec tree).
The RFB wire protocol is **LibVNCServer 0.9.15**, built from the pinned
release tarball (see `PINS.md`); everything that matters for observability
is ours:

- **Capture/differencing**: XShm (MIT-SHM) capture of an X display with a
  polling differencing loop (XGetImage fallback), 32×32 tile grid,
  per-tile **FNV-1a 64-bit** hash, ~20 passes/sec (configurable). Per pass
  with changes: `fb.region_update` (pass seq, changed tile list capped at
  256 with `truncated` flag, union bbox, changed-tile count) and the union
  region handed to LibVNCServer via `rfbMarkRegionAsModified`.
- **Input path**: LibVNCServer pointer/key callbacks → protector gates →
  XTest injection (`XTestFakeMotionEvent/ButtonEvent/KeyEvent`). Each
  accepted input is emitted as `input.pointer`/`input.key` carrying the
  protector verdict, the injection result, and `ack.first_fb_pass` — the
  first subsequent differencing pass whose changed tiles intersect the
  injection point's tile (for keys, the focused window's tile; `-1` with
  `effect:"unobserved"` when no tile can be observed — recorded honestly,
  never fabricated).
- **Events**: one JSON object per line over a Unix stream socket
  (`IU_EVENT_SOCK`), programme common envelope
  (`instrumented-utilities/event/v1`), hash-chained. First record is a
  `tool.header` with tool provenance. Kinds: `session.connect`,
  `session.disconnect`, `fb.region_update`, `fb.full_frame`,
  `input.pointer`, `input.key`, `protector.input_refused`,
  `protector.session_killed`, `protector.config_pinned`,
  `control.command`, `tool.header`.

## Collector

`common/event_collector.py` was **not yet present** in this repo when
Phase 2b landed (a sibling workstream owns it), so this directory ships
its own **`collector.py`** speaking the same core-record protocol
(header record first, then event records, one JSON object per line over
a Unix stream socket). When the common collector lands, the server can
point `IU_EVENT_SOCK` at it unchanged.

## Protectors (all designed-in)

- **Auth**: VNC password auth required; password only from env
  `IU_VNC_PASSWORD` (never hard-coded, never in artifacts). Security type
  None is refused at startup unless `IU_TEST_LOOPBACK=1`, which also
  forces `-localhost` binding (127.0.0.1) and stamps `test_mode:true`
  into session events.
- **Read-only**: server state toggled **only** via the control socket;
  while on, input callbacks drop events pre-injection and emit
  `protector.input_refused{reason:"read_only"}`.
- **Rate limit**: per-session max input events/sec (config, default
  200); excess refused with `protector.input_refused{reason:"rate_limit"}`;
  burst ceiling (config, default 50 refusals within 2s) kills the
  session (`rfbCloseClient` + `protector.session_killed`).
- **Kill semantics**: control `kill_session`/`shutdown` act immediately;
  shutdown drops all clients and its `control.command` record is the
  final control record before exit.
- **Control socket**: Unix socket (`IU_CTL_SOCK`), `SO_PEERCRED` uid
  check == process uid. Commands (one JSON per line): `status`,
  `snapshot` (PNG via libpng when available, else PPM; format recorded
  in the reply; also emits `fb.full_frame`), `set_read_only`,
  `set_rate_limit`, `kill_session`, `shutdown`. Every command gets an
  in-band JSON reply **and** a `control.command` event record.
- **Sink failure**: persistent event-socket write failure stops input
  injection (fail-closed), noted on stderr and in control `status`.
- **Config integrity**: key=value config file; SHA-256 pinned on first
  run (`protector.config_pinned`, pin stored beside the config); a later
  mismatch refuses startup with exit code 3 + stderr.

## Proof

`.github/workflows/vnc-custom-server.yml` (workflow_dispatch only) builds
LibVNCServer from the pinned tarball, builds `iu-vncserver`, and runs
`run_proof.sh`: Xvfb :99 (1024×768×24), collector, server, then
`drive.py` (red rectangle via python-xlib; vncdotool pointer/key;
read-only refusal exercise; snapshot; rate-limit breach → session kill)
and `verify.py`, which asserts the verdicts **from the event log**.
One artifact: `vnc-custom-server-proof` (JSONL event log, snapshot
image, server stderr log, provenance JSON, drive log, verdicts).

## Known limitation (per spec)

LibVNCServer's internal per-client update coalescing sits between our
differencing and the wire; `fb.region_update` is emitted at our
differencing layer, which is the sensing question for this phase.
