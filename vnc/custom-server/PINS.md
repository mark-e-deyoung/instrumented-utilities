# Pinned sources — iu-vncserver (Phase 2b)

| Component | Version / ref | Source URL | SHA-256 |
|---|---|---|---|
| LibVNCServer | 0.9.15, tag `LibVNCServer-0.9.15` | https://github.com/LibVNC/libvncserver/archive/refs/tags/LibVNCServer-0.9.15.tar.gz | `62352c7795e231dfce044beb96156065a05a05c974e5de9e023d688d8ff675d7` |

The SHA-256 above was cross-checked against two independent package
records (FreeBSD ports distinfo for
`LibVNC-libvncserver-LibVNCServer-0.9.15_GH0.tar.gz` and the KDOS
port recipe for the same upstream tarball) on 2026-12-25. The proof
workflow re-downloads the tarball from the pinned URL only, recomputes
the SHA-256, fails the build on mismatch, and records the computed
hash in the artifact's `provenance.json`.

Our own sources (this directory) are hashed into `provenance.json` at
proof time. Toolchain versions (gcc, cmake) are recorded there too.

Tile hash: FNV-1a 64-bit. Full-frame / config hashes: SHA-256.
