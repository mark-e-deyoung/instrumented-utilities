"""Summarize only the fixed owned Edit fixture. No user-supplied targets."""
import hashlib
import json
from pathlib import Path
import sys

BASELINES = {
    "wine": "1257f439d175d5f1e3c08df4c9b86d17c0aefcf7afb49e8cbee859df9fa46df5",
    "windows": "11b7a907f4b00dd441616baee59856ae46df74f4e8ed34c015f405681c4220ba",
}


def summarize(platform, data):
    if not 0 < len(data) <= 8192:
        raise ValueError("invalid fixture length")
    canonical = data.replace(b"\r\n", b"\n")
    digest = hashlib.sha256(canonical).hexdigest()
    if digest != BASELINES[platform]:
        raise ValueError("observation changed, review before updating baseline")
    return dict(schema="owned-edit/v1", platform=platform, trace_sha256=digest,
                samples=3, msaa_child_values=3, retired=2, future_denied=3,
                stale_denied=2, uia_values=3 if platform == "windows" else 0,
                scope="synthetic", may_act=False)


if __name__ == "__main__":
    with Path("owned.txt").open("rb") as stream:
        result = summarize(sys.argv[1], stream.read(8193))
    print(json.dumps(result, sort_keys=True))
    with open("receipt.json", "x", encoding="ascii") as output:
        json.dump(result, output, sort_keys=True)
