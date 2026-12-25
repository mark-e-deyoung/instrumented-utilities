#!/usr/bin/env python3
"""Phase 1 proof verifier — verdict from the artifact alone.

Reads events.jsonl (common-envelope records), provenance.json and the
drive script's readbacks from the proof dir; asserts the spec's proof
points; writes verdict.txt; exit 0 = PASS, 1 = FAIL.

Usage: verify.py <proofDir>
"""
import hashlib
import json
import os
import sys

RESULTS = []


def check(name, ok, detail=""):
    RESULTS.append((name, bool(ok), detail))
    return ok


def canonical(obj) -> bytes:
    return json.dumps(obj, sort_keys=True, separators=(",", ":")).encode("utf-8")


MODIFIERS = {0x10, 0x11, 0x12, 0xA0, 0xA1, 0xA2, 0xA3, 0xA4, 0xA5}
SHIFTS = {0x10, 0xA0, 0xA1}
SHIFTED_DIGITS = {0x30: ")", 0x31: "!", 0x32: "@", 0x33: "#", 0x34: "$",
                  0x35: "%", 0x36: "^", 0x37: "&", 0x38: "*", 0x39: "("}


def vk_char(vk, shift):
    if 0x41 <= vk <= 0x5A:
        return chr(vk) if shift else chr(vk + 32)
    if 0x30 <= vk <= 0x39:
        return SHIFTED_DIGITS[vk] if shift else chr(vk)
    if vk == 0xBD:
        return "_" if shift else "-"
    if vk == 0x20:
        return " "
    return None


def reconstruct(records):
    """Rebuild the typed stream from input.key records, in seq order."""
    out = []
    shift = False
    for rec in records:
        if rec["kind"] != "input.key":
            continue
        p = rec["payload"]
        vk, sc = p.get("vk", 0), p.get("sc", 0)
        down = p.get("down", False)
        up = p.get("up", not down)
        if p.get("unicode"):
            if down and sc >= 32:
                out.append(chr(sc))
            continue
        if vk in MODIFIERS:
            if down and not up and vk in SHIFTS:
                shift = True
            elif up and not down and vk in SHIFTS:
                shift = False
            continue
        if down:
            ch = vk_char(vk, shift)
            if ch is not None:
                out.append(ch)
    return "".join(out)


def norm_text(path):
    if not os.path.exists(path):
        return None
    with open(path, "r", encoding="utf-8", errors="replace") as f:
        return f.read().replace("\r\n", "\n").strip()


def main():
    proof = sys.argv[1]
    events_path = os.path.join(proof, "events.jsonl")
    records = []
    if os.path.exists(events_path):
        with open(events_path, "r", encoding="utf-8") as f:
            for line in f:
                line = line.strip()
                if line:
                    records.append(json.loads(line))
    check("events present", len(records) > 20, f"{len(records)} records")

    # --- Envelope integrity: seq + hash chain, recomputed exactly as
    # the common collector computes it.
    chain_ok = bool(records)
    prev = "0" * 64
    for i, rec in enumerate(records, start=1):
        if rec.get("seq") != i or rec.get("prev_hash") != prev:
            chain_ok = False
            break
        body = {k: v for k, v in rec.items() if k != "hash"}
        if hashlib.sha256(canonical(body)).hexdigest() != rec.get("hash"):
            chain_ok = False
            break
        prev = rec["hash"]
    check("hash chain intact, seq contiguous", chain_ok)

    # --- Provenance: tool block vs the pins the workflow recorded.
    prov = {}
    prov_path = os.path.join(proof, "provenance.json")
    if os.path.exists(prov_path):
        with open(prov_path) as f:
            prov = json.load(f)
    tool = records[0]["tool"] if records else {}
    check("tool block names autohotkey build",
          tool.get("name") == "autohotkey" and tool.get("version") == "1.1.37.02+iu1",
          str(tool.get("version")))
    check("source archive pin matches",
          tool.get("source", {}).get("archive_sha256") == prov.get("source_archive_sha256"),
          str(tool.get("source", {}).get("archive_sha256"))[:16])
    check("patchset pin matches",
          tool.get("patchset_sha256") == prov.get("patchset_sha256"),
          str(tool.get("patchset_sha256"))[:16])
    check("build id is a provenance build",
          bool(tool.get("build_id")) and tool.get("build_id") != "unpinned-dev",
          str(tool.get("build_id")))

    kinds = {}
    for rec in records:
        kinds[rec["kind"]] = kinds.get(rec["kind"], 0) + 1

    # --- Trace content vs the drive script.
    stream = reconstruct(records)
    i1 = stream.find("iu-ok-7391")
    check("SendInput batch reconstructed from trace", i1 >= 0, stream[:60])
    i2 = stream.find("EV", i1 + 1) if i1 >= 0 else -1
    check("Send (event mode) reconstructed after batch", i2 > i1, stream[:60])
    play = [r for r in records if r["kind"] == "input.key"
            and r["payload"].get("os_result") == "journal_playback"
            and r["payload"].get("down")]
    check("SendPlay events recorded at dispatch", len(play) >= 2, f"{len(play)} records")
    check("PL in reconstructed stream (info)",
          "PL" in stream, "journal playback timing is the OS's; not gating"
          if "PL" not in stream else "")
    flushes = [r["payload"] for r in records if r["kind"] == "input.flush"]
    check("SendInput flush closed with full OS result",
          any(f.get("mode") == "sendinput" and f.get("os_result") == f.get("requested")
              and f.get("requested", 0) >= 20 for f in flushes),
          str(flushes[:3]))
    check("pointer + mouse button records present",
          kinds.get("input.pointer", 0) >= 1 and kinds.get("input.mouse_button", 0) >= 1,
          str({k: kinds[k] for k in kinds if k.startswith("input.")}))

    # --- Protectors.
    refusals = [r["payload"] for r in records if r["kind"] == "protector.input_refused"]
    reasons = {r.get("reason") for r in refusals}
    check("burst refused whole (rate_limit)", "rate_limit" in reasons, str(reasons))
    check("burst characters absent from trace", "xxxx" not in stream)
    check("paused send refused", "paused" in reasons, str(reasons))
    check("aborted send refused", "aborted" in reasons, str(reasons))
    check("config pinned on first run", kinds.get("protector.config_pinned", 0) == 1,
          str(kinds.get("protector.config_pinned", 0)))
    cmds = {r["payload"].get("command"): r["payload"].get("outcome")
            for r in records if r["kind"] == "control.command"}
    check("control commands ACKed in-stream",
          all(cmds.get(c) == "acked" for c in ("pause", "resume", "abort")),
          str(cmds))

    # --- Target readbacks (ground truth from Notepad itself).
    rb1 = norm_text(os.path.join(proof, "readback1.txt"))
    rb2 = norm_text(os.path.join(proof, "readback2.txt"))
    rb3 = norm_text(os.path.join(proof, "readback3.txt"))
    check("readback1 has batch + event text",
          rb1 is not None and "iu-ok-7391" in rb1 and "EV" in rb1, repr(rb1))
    check("burst changed nothing in target", rb2 is not None and rb2 == rb1,
          repr(rb2))
    check("final text unchanged, markers absent",
          rb3 is not None and rb3 == rb1 and "PAUSED-MARKER" not in rb3
          and "ABORT-MARKER" not in rb3 and "xxxx" not in rb3,
          repr(rb3))

    verdict = all(ok for name, ok, _ in RESULTS
                  if name != "PL in reconstructed stream (info)")
    lines = [("PASS " if ok else "FAIL ") + name + (f" — {detail}" if detail else "")
             for name, ok, detail in RESULTS]
    lines.append("VERDICT: " + ("PASS" if verdict else "FAIL"))
    with open(os.path.join(proof, "verdict.txt"), "w") as f:
        f.write("\n".join(lines) + "\n")
    print("\n".join(lines))
    return 0 if verdict else 1


if __name__ == "__main__":
    sys.exit(main())
