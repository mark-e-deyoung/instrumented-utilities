#!/bin/bash
# In-container census for the minimal-base spike (Foundry issue #63).
# Runs inside BOTH the baseline (WineBot current base) and the candidate
# (forky-slim + WineHQ 11) images so the numbers are taken identically.
# Usage: measure.sh /out   (writes measure.txt + packages.txt into /out)
set -u
OUT="${1:-/out}"
mkdir -p "$OUT"
{
  echo "== wine --version =="
  wine --version 2>&1 || echo "(wine not runnable)"
  echo "== os-release =="
  head -3 /etc/os-release
  echo "== architectures =="
  echo "primary: $(dpkg --print-architecture)"
  echo "foreign: $(dpkg --print-foreign-architectures)"
  echo "== wine packages =="
  dpkg-query -W -f='${Package} ${Version} ${Architecture}\n' 2>/dev/null | grep -i wine || true
} > "$OUT/measure.txt" 2>&1
dpkg-query -W -f='${Package} ${Version} ${Architecture}\n' | sort > "$OUT/packages.txt"
{
  echo "== package counts =="
  echo "total: $(wc -l < "$OUT/packages.txt")"
  echo "i386:  $(grep -c ' i386$' "$OUT/packages.txt" || true)"
  echo "amd64: $(grep -c ' amd64$' "$OUT/packages.txt" || true)"
  echo "all:   $(grep -c ' all$' "$OUT/packages.txt" || true)"
} >> "$OUT/measure.txt"
cat "$OUT/measure.txt"
