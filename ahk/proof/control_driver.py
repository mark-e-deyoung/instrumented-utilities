#!/usr/bin/env python3
"""Phase 1 proof: control-channel driver for the instrumented AHK build.

Coordinates with drive.ahk via flag files in the proof dir:
  - waits for ctl-ready.flag (drive is about to attempt a paused send)
  - connects to the interpreter's control socket, sends `pause`,
    waits for the ACK reply, then writes ctl-go.flag
  - after a settle delay sends `resume` then `abort` (ACK each),
    then writes ctl-go2.flag (drive now attempts the aborted send)

Usage: control_driver.py <proofDir> <controlPort>
Every step is timeout-guarded; on any failure it records the error in
control-driver.log and still writes the go flags so the drive script
can finish and the artifact shows what actually happened.
"""
import os
import socket
import sys
import time

TIMEOUT = 90.0


def log(proof_dir, msg):
    with open(os.path.join(proof_dir, "control-driver.log"), "a") as f:
        f.write(msg + "\n")


def wait_for(path, timeout=TIMEOUT):
    deadline = time.time() + timeout
    while time.time() < deadline:
        if os.path.exists(path):
            return True
        time.sleep(0.1)
    return False


class Control:
    def __init__(self, port, proof_dir):
        self.sock = None
        self.buf = b""
        deadline = time.time() + TIMEOUT
        while time.time() < deadline:
            try:
                self.sock = socket.create_connection(("127.0.0.1", port), timeout=5)
                break
            except OSError:
                self.sock = None
                time.sleep(0.25)
        if self.sock is None:
            raise RuntimeError(f"control port {port} never accepted a connection")
        log(proof_dir, f"connected to control port {port}")

    def command(self, cmd, proof_dir):
        self.sock.sendall((cmd + "\n").encode())
        deadline = time.time() + 15
        while time.time() < deadline:
            nl = self.buf.find(b"\n")
            if nl >= 0:
                line = self.buf[:nl].decode("utf-8", "replace")
                self.buf = self.buf[nl + 1:]
                log(proof_dir, f"{cmd!r} -> {line}")
                return line
            chunk = self.sock.recv(4096)
            if not chunk:
                raise RuntimeError(f"control socket closed awaiting ACK for {cmd!r}")
            self.buf += chunk
        raise RuntimeError(f"timeout awaiting ACK for {cmd!r}")


def main():
    proof_dir = sys.argv[1]
    port = int(sys.argv[2])
    go = os.path.join(proof_dir, "ctl-go.flag")
    go2 = os.path.join(proof_dir, "ctl-go2.flag")
    try:
        if not wait_for(os.path.join(proof_dir, "ctl-ready.flag")):
            raise RuntimeError("drive never signalled ctl-ready")
        ctl = Control(port, proof_dir)
        ctl.command("ping", proof_dir)
        ctl.command("pause", proof_dir)
        open(go, "w").write("go")
        time.sleep(2.0)  # drive attempts PAUSED-MARKER inside this window
        ctl.command("resume", proof_dir)
        ctl.command("abort", proof_dir)
        open(go2, "w").write("go")
        log(proof_dir, "control sequence complete")
    except Exception as e:  # never wedge the drive script
        log(proof_dir, f"ERROR: {e}")
        for flag in (go, go2):
            if not os.path.exists(flag):
                open(flag, "w").write("error")
    return 0


if __name__ == "__main__":
    sys.exit(main())
