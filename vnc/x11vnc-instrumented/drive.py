#!/usr/bin/env python3
"""Drive script for the instrumented x11vnc runner proof.

Phases:
  main    - hold a VNC connection open, draw a filled red rectangle
            200x120 at (100,80) on the X display via python-xlib (this
            change does NOT go through VNC), wait for scan passes, then
            send pointer move to (300,200), left click, key 'a' via RFB,
            and capture a screenshot PNG.
  refused - connect via RFB and send a click + key; used against a
            view-only (-viewonly) server, expecting protector refusals.
"""
import argparse
import time


def draw_rect(display_name):
    from Xlib import display as xdisplay
    d = xdisplay.Display(display_name)
    root = d.screen().root
    gc = root.create_gc(foreground=0xFF0000)
    root.fill_rectangle(gc, 100, 80, 200, 120)
    d.flush()
    d.sync()
    return d


def vnc_client(server, password):
    from vncdotool import api
    return api.connect(server, password=password)


def main_phase(args):
    d = None
    client = vnc_client(args.server, args.password)
    try:
        time.sleep(1.0)
        d = draw_rect(args.display)
        time.sleep(3.0)  # let several scan passes observe the rectangle
        client.mouseMove(300, 200)
        time.sleep(0.3)
        client.mousePress(1)
        time.sleep(0.3)
        client.keyPress("a")
        time.sleep(1.0)
        if args.capture:
            client.captureScreen(args.capture)
        time.sleep(0.5)
    finally:
        try:
            client.disconnect()
        except Exception:
            pass
        if d is not None:
            d.close()


def refused_phase(args):
    client = vnc_client(args.server, args.password)
    try:
        time.sleep(0.5)
        client.mouseMove(300, 200)
        client.mousePress(1)
        client.keyPress("a")
        time.sleep(1.0)
    finally:
        try:
            client.disconnect()
        except Exception:
            pass


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--phase", choices=["main", "refused"], required=True)
    ap.add_argument("--display", default=":99")
    ap.add_argument("--server", default="127.0.0.1::5900")
    ap.add_argument("--password", default="iupasswd")
    ap.add_argument("--capture", default=None)
    a = ap.parse_args()
    if a.phase == "main":
        main_phase(a)
    else:
        refused_phase(a)
    print(f"drive phase {a.phase} done")
