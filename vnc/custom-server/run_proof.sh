#!/usr/bin/env bash
# iu-vncserver proof runner (Phase 2b). Expects:
#   IU_LIBVNC_PREFIX (default /tmp/lvnc/install), build dir $BUILD_DIR
# Produces $PROOF_DIR with events.jsonl, snapshot image, server.log,
# drive.log, verdicts.txt, provenance.json.
# All sub-steps are timeout-bounded and logs are streamed to stdout so a
# hang is diagnosable from the job log even if the step is killed.
set -u
HERE="$(cd "$(dirname "$0")" && pwd)"
BUILD_DIR="${BUILD_DIR:-/tmp/iu-build}"
PROOF_DIR="${PROOF_DIR:-$PWD/proof}"
WORK=/tmp/iu-run
rm -rf "$WORK" "$PROOF_DIR"
mkdir -p "$WORK" "$PROOF_DIR"

# job-local random VNC password, never echoed
export IU_VNC_PASSWORD="$(head -c 18 /dev/urandom | od -An -tx1 | tr -d ' \n')"
export IU_EVENT_SOCK="$WORK/events.sock"
export IU_CTL_SOCK="$WORK/control.sock"
export IU_SNAPSHOT_PATH="$WORK/snapshot.png"
export IU_CONFIG="$WORK/iu-vncserver.conf"
export DISPLAY=:99
export DRIVE_DISPLAY=:99
export DRIVE_RESULT="$WORK/drive-result.json"

cat > "$IU_CONFIG" <<'EOF'
port=5900
tile_size=32
pass_hz=20
rate_limit=200
burst_refusals=10
burst_window_sec=2
display=:99
EOF

cleanup() {
  [ -n "${SRV_PID:-}" ] && kill "$SRV_PID" 2>/dev/null || true
  [ -n "${COL_PID:-}" ] && kill "$COL_PID" 2>/dev/null || true
  [ -n "${XVFB_PID:-}" ] && kill "$XVFB_PID" 2>/dev/null || true
}
trap cleanup EXIT

echo "== run_proof: starting Xvfb =="
Xvfb :99 -screen 0 1024x768x24 >"$WORK/xvfb.log" 2>&1 &
XVFB_PID=$!
sleep 2

echo "== run_proof: starting collector =="
python3 "$HERE/collector.py" --sock "$IU_EVENT_SOCK" --out "$WORK/events.jsonl" >"$WORK/collector.log" 2>&1 &
COL_PID=$!
sleep 0.5

echo "== run_proof: starting server =="
"$BUILD_DIR/iu-vncserver" >"$WORK/server.log" 2>&1 &
SRV_PID=$!
sleep 1
echo "--- server.log so far ---"; cat "$WORK/server.log" || true; echo "---"

echo "== run_proof: running drive (timeout 240s) =="
set +e
timeout 240 python3 "$HERE/drive.py" 2>&1 | tee "$WORK/drive.log"
DRIVE_RC=${PIPESTATUS[0]}
set -e
echo "run_proof: drive_rc=$DRIVE_RC"
# server should have exited via control shutdown; give it a moment
for i in $(seq 1 20); do kill -0 "$SRV_PID" 2>/dev/null || break; sleep 0.5; done
if kill -0 "$SRV_PID" 2>/dev/null; then
  echo "run_proof: server did not exit after shutdown command; killing" >&2
  kill "$SRV_PID" 2>/dev/null || true
  sleep 1; kill -9 "$SRV_PID" 2>/dev/null || true
fi
wait "$SRV_PID" 2>/dev/null; SRV_RC=$?
SRV_PID=""
for i in $(seq 1 10); do kill -0 "$COL_PID" 2>/dev/null || break; sleep 0.5; done
kill "$COL_PID" 2>/dev/null || true
wait "$COL_PID" 2>/dev/null; COL_PID=""
echo "run_proof: server_rc=$SRV_RC"
echo "--- server.log ---"; cat "$WORK/server.log" || true
echo "--- collector.log ---"; cat "$WORK/collector.log" || true

cp "$WORK/events.jsonl" "$PROOF_DIR/events.jsonl" 2>/dev/null || echo '{"collector":"no events file"}' > "$PROOF_DIR/events.jsonl"
cp "$WORK/server.log" "$PROOF_DIR/server.log"
cp "$WORK/drive.log" "$PROOF_DIR/drive.log"
[ -f "$IU_SNAPSHOT_PATH" ] && cp "$IU_SNAPSHOT_PATH" "$PROOF_DIR/snapshot.png" || true
ls -la "$PROOF_DIR"

set +e
python3 "$HERE/verify.py" "$PROOF_DIR/events.jsonl" "$DRIVE_RESULT" | tee "$PROOF_DIR/verdicts.txt"
VERIFY_RC=${PIPESTATUS[0]}
set -e
if [ "$DRIVE_RC" != "0" ]; then echo "run_proof: drive script failed rc=$DRIVE_RC"; exit 1; fi
exit "$VERIFY_RC"
