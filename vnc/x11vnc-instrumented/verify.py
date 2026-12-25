#!/usr/bin/env python3
"""Verdict logic for the instrumented x11vnc proof.

Reads the collector JSONL event log and prints one PASS/FAIL line per
assertion. Rectangle under test: filled 200x120 at (100,80), i.e.
x 100..300, y 80..200. Slack: 64 px on each edge.
"""
import argparse
import hashlib
import json
import sys

SLACK = 64
RECT = (100, 80, 300, 200)


def canonical(obj) -> bytes:
    return json.dumps(obj, sort_keys=True, separators=(",", ":")).encode("utf-8")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--log", required=True)
    ap.add_argument("--expect-refused", action="store_true")
    args = ap.parse_args()

    records = []
    with open(args.log) as fh:
        for line in fh:
            line = line.strip()
            if line:
                records.append(json.loads(line))

    results = []

    # Hash chain integrity
    prev = "0" * 64
    chain_ok = True
    for r in records:
        if r.get("prev_hash") != prev:
            chain_ok = False
            break
        body = {k: v for k, v in r.items() if k != "hash"}
        if hashlib.sha256(canonical(body)).hexdigest() != r.get("hash"):
            chain_ok = False
            break
        prev = r["hash"]
    results.append(("hash_chain_intact", chain_ok, f"{len(records)} records"))

    fb = [r for r in records if r.get("kind") == "fb.region_update"]
    cover = None
    for r in fb:
        b = r.get("payload", {}).get("bbox", {})
        if (b.get("x1", 10**9) <= RECT[0] + SLACK and b.get("x2", -1) >= RECT[2] - SLACK
                and b.get("y1", 10**9) <= RECT[1] + SLACK and b.get("y2", -1) >= RECT[3] - SLACK
                and b.get("x1", 10**9) < RECT[2] and b.get("x2", -1) > RECT[0]):
            cover = r
            break
    results.append(("fb.region_update_covers_rectangle", cover is not None,
                    f"{len(fb)} fb records; covering bbox: "
                    f"{cover['payload']['bbox'] if cover else None}"))

    ptr = [r for r in records if r.get("kind") == "input.pointer"
           and r.get("payload", {}).get("result") == "injected"]
    ptr_at = [r for r in ptr if r["payload"].get("x") == 300 and r["payload"].get("y") == 200]
    results.append(("input.pointer_injected_at_300_200", len(ptr_at) > 0,
                    f"{len(ptr)} injected pointer records"))

    key = [r for r in records if r.get("kind") == "input.key"
           and r.get("payload", {}).get("result") == "injected"
           and r.get("payload", {}).get("keysym") == 97]
    results.append(("input.key_injected_a_keysym97", len(key) > 0,
                    f"{len(key)} injected 'a' key records"))

    if args.expect_refused:
        ref = [r for r in records if r.get("kind") == "protector.input_refused"
               and r.get("payload", {}).get("reason") == "read_only"]
        results.append(("protector.input_refused_read_only", len(ref) > 0,
                        f"{len(ref)} refused records"))

    all_pass = True
    for name, ok, detail in results:
        print(f"{'PASS' if ok else 'FAIL'} {name} ({detail})")
        all_pass = all_pass and ok
    print("VERDICT: " + ("PASS" if all_pass else "FAIL"))
    return 0 if all_pass else 1


if __name__ == "__main__":
    sys.exit(main())
