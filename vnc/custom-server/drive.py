#!/usr/bin/env python3
"""Drive script for the iu-vncserver proof (Phase 2b).

Steps:
 1. draw a filled red rectangle 200x120 at (100,80) on :99 via python-xlib
 2. vncdotool: connect, pointer move (300,200), click, key 'a'
 3. control socket: set_read_only true -> vncdotool click (must be refused);
    set_read_only false
 4. control socket: snapshot
 5. control socket: set_rate_limit 5; fire 30 rapid keys; expect refusals
    and a session kill at the burst ceiling (proof config sets
    burst_refusals=10), observed as a client disconnect
 6. control socket: shutdown
"""
import json, os, socket, sys, time

VNC_HOSTPORT = "127.0.0.1::5900"
PASSWORD = os.environ["IU_VNC_PASSWORD"]
CTL = os.environ["IU_CTL_SOCK"]
DISPLAY = os.environ.get("DRIVE_DISPLAY", ":99")

def log(msg):
    print(f"[drive] {msg}", flush=True)

def ctl(cmd):
    s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    s.settimeout(10)
    s.connect(CTL)
    s.sendall((json.dumps(cmd) + "\n").encode())
    data = b""
    while b"\n" not in data:
        chunk = s.recv(4096)
        if not chunk:
            break
        data += chunk
    s.close()
    reply = json.loads(data.split(b"\n")[0])
    log(f"ctl {cmd.get('command')} -> {reply}")
    return reply

def wait_port(port=5900, timeout=30):
    t0 = time.time()
    while time.time() - t0 < timeout:
        try:
            s = socket.create_connection(("127.0.0.1", port), timeout=2)
            s.close(); return True
        except OSError:
            time.sleep(0.25)
    return False

def main():
    from Xlib import display as xdisplay
    from vncdotool import api as vncapi

    if not wait_port():
        log("FATAL: server port never opened"); return 1
    time.sleep(0.5)

    # (1) draw rectangle
    d = xdisplay.Display(DISPLAY)
    scr = d.screen()
    root = scr.root
    cmap = scr.default_colormap
    red = cmap.alloc_color(65535, 0, 0).pixel
    gc = root.create_gc(foreground=red)
    root.fill_rectangle(gc, 100, 80, 200, 120)
    d.sync()
    log("drew filled red rectangle 200x120 at (100,80)")
    time.sleep(1.0)

    # (2) vncdotool input sequence
    c = vncapi.connect(VNC_HOSTPORT, password=PASSWORD)
    c.mouseMove(300, 200)
    time.sleep(0.2)
    c.mousePress(1)
    time.sleep(0.2)
    c.keyPress("a")
    log("vncdotool session 1: move(300,200) click key 'a' done")
    time.sleep(1.2)  # allow ack resolution window to elapse
    c.disconnect()
    time.sleep(0.3)

    # (3) read-only exercise
    ctl({"command": "set_read_only", "value": True})
    c2 = vncapi.connect(VNC_HOSTPORT, password=PASSWORD)
    c2.mousePress(1)
    log("vncdotool session 2: click while read_only (must be refused)")
    time.sleep(0.5)
    try: c2.disconnect()
    except Exception as e: log(f"session2 disconnect note: {e}")
    ctl({"command": "set_read_only", "value": False})

    # (4) snapshot
    rep = ctl({"command": "snapshot"})
    log(f"snapshot reply: {rep}")
    time.sleep(0.3)

    # (5) rate-limit exercise
    ctl({"command": "set_rate_limit", "value": 5})
    c3 = vncapi.connect(VNC_HOSTPORT, password=PASSWORD)
    killed = False
    try:
        for i in range(30):
            c3.keyPress("b")
    except Exception as e:
        killed = True
        log(f"session 3: client error during rapid keys (disconnect observed): {type(e).__name__}: {e}")
    time.sleep(0.8)
    # probe: if the session is dead, a round-trip must fail or hang
    import threading
    probe = {}
    def _probe():
        try:
            c3.refreshScreen()
            probe["ok"] = True
        except Exception as e:
            probe["err"] = f"{type(e).__name__}: {e}"
    t = threading.Thread(target=_probe, daemon=True)
    t.start(); t.join(timeout=6)
    if "err" in probe:
        killed = True
        log(f"session 3: post-burst probe failed (disconnect observed): {probe['err']}")
    elif t.is_alive():
        killed = True
        log("session 3: post-burst probe hung >6s (disconnect observed)")
    else:
        log("session 3: post-burst probe unexpectedly succeeded")
    log(f"session 3: disconnect_observed={killed}")
    with open(os.environ.get("DRIVE_RESULT", "drive-result.json"), "w") as f:
        json.dump({"rate_limit_disconnect_observed": killed,
                   "snapshot_format": rep.get("format")}, f)
    # NOTE: vncdotool's disconnect() hangs on a server-killed connection
    # (its deferred never fires) — run it in a daemon thread with a bound.
    import threading as _th
    def _safe_disconnect():
        try: c3.disconnect()
        except Exception: pass
    _dt = _th.Thread(target=_safe_disconnect, daemon=True)
    _dt.start(); _dt.join(timeout=5)
    log("session 3: disconnect attempt bounded (daemon thread)")

    # (6) shutdown
    try:
        ctl({"command": "shutdown"})
    except Exception as e:
        log(f"shutdown reply note: {e}")
    log("drive complete")
    return 0

if __name__ == "__main__":
    sys.exit(main())
