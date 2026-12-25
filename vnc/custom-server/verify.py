#!/usr/bin/env python3
"""Verdict assertions for the iu-vncserver proof, run against the
collected JSONL event log (the artifact), not against workflow status.
Prints one PASS/FAIL line per assertion; exit 1 if any FAIL.
"""
import hashlib, json, sys

def main(path, result_path=None):
    records = []
    with open(path) as f:
        for line in f:
            line = line.strip()
            if line:
                records.append(json.loads(line))
    verdicts = []
    def check(name, ok, detail=""):
        verdicts.append((name, bool(ok), detail))
        print(f"ASSERT {'PASS' if ok else 'FAIL'}: {name} {detail}", flush=True)

    kinds = [r.get("kind") for r in records]
    check("header record first with tool provenance",
          records and records[0].get("kind") == "tool.header"
          and records[0].get("payload", {}).get("tool_name") == "iu-vncserver")
    check("protector.config_pinned present (first-run TOFU)",
          "protector.config_pinned" in kinds)
    check("hash chain intact",
          all(records[i].get("prev_hash") == records[i-1].get("hash")
              for i in range(1, len(records))) and len(records) > 5,
          f"records={len(records)}")
    check("session.connect present", "session.connect" in kinds)
    check("session.disconnect present", "session.disconnect" in kinds)

    # rectangle: 200x120 at (100,80), tile 32 -> tiles x 3..9, y 2..6;
    # union bbox must cover (100,80)-(300,200) within +/-1 tile (32px)
    rect_ok, rect_detail = False, ""
    for r in records:
        if r.get("kind") == "fb.region_update":
            bb = r["payload"].get("union_bbox", {})
            if (bb.get("x", 9999) <= 100 + 32 and bb.get("y", 9999) <= 80 + 32
                    and bb.get("x", 0) + bb.get("w", 0) >= 300 - 32
                    and bb.get("y", 0) + bb.get("h", 0) >= 200 - 32
                    and bb.get("x", 9999) >= 100 - 32 and bb.get("y", 9999) >= 80 - 32):
                rect_ok = True; rect_detail = f"bbox={bb} pass={r['payload'].get('pass_seq')}"
                break
    check("fb.region_update covering rectangle bbox (+/-1 tile)", rect_ok, rect_detail)

    ptr = [r for r in records if r.get("kind") == "input.pointer"
           and r["payload"].get("injection_result") == "injected" and "ack" in r["payload"]]
    key = [r for r in records if r.get("kind") == "input.key"
           and r["payload"].get("injection_result") in ("injected", "no_keycode") and "ack" in r["payload"]]
    check("input.pointer ACKed with injection result", len(ptr) >= 1,
          f"count={len(ptr)} ack0={ptr[0]['payload']['ack'] if ptr else None}")
    check("input.key ACKed with injection result", len(key) >= 1,
          f"count={len(key)} ack0={key[0]['payload']['ack'] if key else None}")

    ro = [r for r in records if r.get("kind") == "protector.input_refused"
          and r["payload"].get("reason") == "read_only"]
    check("protector.input_refused read_only present", len(ro) >= 1, f"count={len(ro)}")

    rl = [r for r in records if r.get("kind") == "protector.input_refused"
          and r["payload"].get("reason") == "rate_limit"]
    check("protector.input_refused rate_limit present", len(rl) >= 1, f"count={len(rl)}")
    check("protector.session_killed present", "protector.session_killed" in kinds)

    ff = [r for r in records if r.get("kind") == "fb.full_frame"
          and len(r["payload"].get("sha256", "")) == 64]
    check("fb.full_frame present with SHA-256 hash", len(ff) >= 1, f"count={len(ff)}")

    cc = [r for r in records if r.get("kind") == "control.command"]
    check("control.command records present", len(cc) >= 3, f"count={len(cc)}")
    check("final control.command is shutdown",
          bool(cc) and cc[-1]["payload"].get("command") == "shutdown",
          f"last={cc[-1]['payload'] if cc else None}")

    if result_path:
        try:
            with open(result_path) as f:
                res = json.load(f)
            check("drive observed rate-limit session disconnect",
                  res.get("rate_limit_disconnect_observed") is True)
        except Exception as e:
            check("drive observed rate-limit session disconnect", False, str(e))

    failed = [v for v in verdicts if not v[1]]
    print(f"VERDICT: {len(verdicts) - len(failed)}/{len(verdicts)} assertions PASS", flush=True)
    return 1 if failed else 0

if __name__ == "__main__":
    sys.exit(main(sys.argv[1], sys.argv[2] if len(sys.argv) > 2 else None))
