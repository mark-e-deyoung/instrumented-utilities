# Pinned sources — instrumented AutoHotkey (Phase 1)

| Component | Version / ref | Source URL | SHA-256 |
|---|---|---|---|
| AutoHotkey source | v1.1.37.02, tag `v1.1.37.02` → commit `16ea5db9247812593c53bbb0444422524cf1a1df` | https://github.com/AutoHotkey/AutoHotkey/archive/refs/tags/v1.1.37.02.zip | `2b1d94e5d9b94b6a6dc3a2565bc65e74fef93ac2c34bb57fe182ffb4ab20fe92` |

The archive SHA-256 was computed from the actual download on
2026-12-25. The build workflow re-downloads the archive from the
pinned URL only, recomputes the SHA-256, and fails the build on
mismatch (fail closed).

The carried patch (`patches/autohotkey-1.1.37.02-iu.patch`) is our
own source in this repository; its SHA-256 is computed at build time
and recorded in the artifact's `provenance.json` and in the built
interpreter's event-stream tool block (`patchset_sha256`) — it is a
recorded provenance value, not a pre-registered pin, because the
patch's authority is this repository itself.
