#!/usr/bin/env python3
"""Event collector for iu-vncserver (programme common sink).

NOTE (Phase 2b): common/event_collector.py was not yet present in the
repo when this workstream landed, so this is the collector shipped with
the custom server. Protocol (shared with the common design): one JSON
object per line over a Unix stream socket; the first record is a header
record with tool provenance, followed by event records. Records are
appended verbatim to the output JSONL file; hash-chain fields are
produced by the server and verified by verify.py.
"""
import argparse, os, socket, sys

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--sock", required=True)
    ap.add_argument("--out", required=True)
    args = ap.parse_args()
    if os.path.exists(args.sock):
        os.unlink(args.sock)
    srv = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    srv.bind(args.sock)
    srv.listen(1)
    print(f"collector: listening on {args.sock}", flush=True)
    conn, _ = srv.accept()
    n = 0
    with open(args.out, "wb") as f:
        buf = b""
        while True:
            chunk = conn.recv(65536)
            if not chunk:
                break
            buf += chunk
            while b"\n" in buf:
                line, buf = buf.split(b"\n", 1)
                if line.strip():
                    f.write(line + b"\n"); f.flush(); n += 1
        if buf.strip():
            f.write(buf + b"\n"); n += 1
    print(f"collector: wrote {n} records to {args.out}", flush=True)
    return 0

if __name__ == "__main__":
    sys.exit(main())
