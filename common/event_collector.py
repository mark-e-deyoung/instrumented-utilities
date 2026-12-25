#!/usr/bin/env python3
"""Instrumented Utilities Programme - shared event collector.

Listens on a Unix stream socket, or on a loopback TCP socket with
--tcp (for Windows producers, whose native transport is loopback TCP;
the bind is enforced to loopback addresses only). The instrumented
process connects and sends one JSON object per line ("core records":
{"kind": ..., "payload": {...}}). The first record on a connection is
a header:
    {"iu_header": true, "tool": {...provenance...}}
whose tool block is stamped into every subsequent enveloped record.

Each core record is wrapped in the common envelope
(schema "instrumented-utilities/event/v1"), given a per-stream sequence
number starting at 1, a uuid event_id, UTC + monotonic timestamps, and a
SHA-256 hash chain (hash over the canonical JSON of the record excluding
the hash field, including prev_hash). Output is JSONL.

Stdlib only. Usage:
    event_collector.py --socket /tmp/iu.sock --out events.jsonl \
        [--tool-name x11vnc] [--session-id <uuid>]
    event_collector.py --tcp 127.0.0.1:47811 --out events.jsonl \
        [--tool-name autohotkey] [--session-id <uuid>]
"""
import argparse
import hashlib
import json
import os
import socket
import sys
import threading
import time
import uuid
from datetime import datetime, timezone

GENESIS = "0" * 64


def canonical(obj) -> bytes:
    return json.dumps(obj, sort_keys=True, separators=(",", ":")).encode("utf-8")


class Collector:
    def __init__(self, out_path, tool_fallback, session_id):
        self.out = open(out_path, "a", buffering=1)  # line buffered
        self.lock = threading.Lock()
        self.seq = 0
        self.prev_hash = GENESIS
        self.tool = tool_fallback
        self.session_id = session_id

    def handle_record(self, rec):
        if rec.get("iu_header"):
            if isinstance(rec.get("tool"), dict):
                with self.lock:
                    self.tool = rec["tool"]
            return
        with self.lock:
            self.seq += 1
            now = datetime.now(timezone.utc)
            env = {
                "schema": "instrumented-utilities/event/v1",
                "seq": self.seq,
                "event_id": str(uuid.uuid4()),
                "ts_utc": now.strftime("%Y-%m-%dT%H:%M:%S.") + f"{now.microsecond // 1000:03d}Z",
                "ts_mono_ns": time.monotonic_ns(),
                "session_id": self.session_id,
                "tool": self.tool,
                "kind": rec.get("kind", "unknown"),
                "payload": rec.get("payload", {}),
                "prev_hash": self.prev_hash,
            }
            env["hash"] = hashlib.sha256(canonical(env)).hexdigest()
            self.prev_hash = env["hash"]
            self.out.write(json.dumps(env, separators=(",", ":")) + "\n")
            self.out.flush()

    def handle_conn(self, conn):
        buf = b""
        with conn:
            while True:
                try:
                    chunk = conn.recv(65536)
                except OSError:
                    break
                if not chunk:
                    break
                buf += chunk
                while b"\n" in buf:
                    line, buf = buf.split(b"\n", 1)
                    line = line.strip()
                    if not line:
                        continue
                    try:
                        rec = json.loads(line.decode("utf-8", "replace"))
                    except ValueError:
                        continue
                    if isinstance(rec, dict):
                        self.handle_record(rec)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--socket", default=None,
                    help="Unix socket path (default transport)")
    ap.add_argument("--tcp", default=None, metavar="HOST:PORT",
                    help="loopback TCP listen address instead of a Unix socket")
    ap.add_argument("--out", required=True)
    ap.add_argument("--tool-name", default="unknown")
    ap.add_argument("--session-id", default=None)
    args = ap.parse_args()

    if bool(args.socket) == bool(args.tcp):
        print("collector: exactly one of --socket / --tcp is required", file=sys.stderr)
        return 2

    collector = Collector(args.out, {"name": args.tool_name},
                          args.session_id or str(uuid.uuid4()))
    if args.tcp:
        host, sep, port = args.tcp.rpartition(":")
        if not sep or host not in ("127.0.0.1", "localhost", "::1"):
            print("collector: --tcp bind is restricted to loopback", file=sys.stderr)
            return 2
        family = socket.AF_INET6 if host == "::1" else socket.AF_INET
        srv = socket.socket(family, socket.SOCK_STREAM)
        srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        srv.bind(("127.0.0.1" if host == "localhost" else host, int(port)))
        where = args.tcp
    else:
        if os.path.exists(args.socket):
            os.unlink(args.socket)
        srv = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        srv.bind(args.socket)
        where = args.socket
    srv.listen(16)
    print(f"collector listening on {where} -> {args.out}", file=sys.stderr, flush=True)
    try:
        while True:
            conn, _ = srv.accept()
            threading.Thread(target=collector.handle_conn, args=(conn,), daemon=True).start()
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    sys.exit(main())
