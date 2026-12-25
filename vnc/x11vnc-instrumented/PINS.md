# Pins — instrumented x11vnc (Phase 2a)

| Item | Pin |
|---|---|
| Upstream source | LibVNC/x11vnc release tag `0.9.16` |
| Tarball URL | https://github.com/LibVNC/x11vnc/archive/refs/tags/0.9.16.tar.gz |
| Tarball SHA-256 | `885e5b5f5f25eec6f9e4a1e8be3d0ac71a686331ee1cfb442dba391111bd32bd` |
| Carried patch | `patches/x11vnc-0.9.16-iu.patch` (SHA-256 recorded per-build in the proof artifact's provenance.json; also passed to the instrumented process as `IU_PATCHSET_SHA256`) |
| Event schema | `instrumented-utilities/event/v1` (see repo root README / programme spec) |
| Collector | `common/event_collector.py` (stdlib-only Python 3) |
| Runner | GitHub Actions `ubuntu-latest`, workflow_dispatch only |

The workflow downloads the tarball from the pinned URL only, verifies the
SHA-256 above before building, and records the observed hash in the proof
artifact. Nothing is pushed to any upstream or external provider.
