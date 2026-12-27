#!/usr/bin/python3 -I
"""A stub of the bridge for the manager's tests: it listens on the control socket as the bridge does (BRIDGE.md) and
plays one of standin/scripts as the bridge would tell it, with no engine, no transport and no picture. Apache-2.0.

    stub_bridge.py --socket PATH --script FILE --log FILE [--hello VERSION]

What the stand-in engine's steps become (the bridge's work, done here by hand):

    session_start           attached (usb), negotiating, session (the phone's label, the size of the script's first clip)
    focus                   focus, with an id counting from 1; without a focus_reply in 500 ms the engine's own default
                            is taken, as engine patch 0002 does, and written to the log as focus_default
    status                  media: now_playing; navigation: next_turn; phone: calling (on when the text has a call)
    session_end             ended (phone), detached
    crash                   the socket is closed and the program ends with 137, as a killed engine would leave it
    end                     the script is over; the socket stays open until the test ends it
    video, audio, wait_config   nothing: the data plane is not the manager's

and two steps of its own, for what the engine's scripts cannot say:

    {at: 1, do: bridge, event: {...}}     a message of the bridge as it is written
    {at: 1, do: raw, text: "..."}         a packet that is not a message at all

The manager's commands are answered as the bridge would: `end` with ended (person), and the rest of the script
is not played; `connect` (after the person's end) with attached, negotiating and a session. Each line of the log is one JSON
object: {"got": command}, {"sent": message}, {"focus_default": id}. Nothing here is the phone's: the label and the
titles are made up.
"""
import argparse
import json
import os
import re
import select
import socket
import sys
import time

import yaml

LABEL = "Stand-in phone 7"           # made up; the privacy case looks for it in the manager's log
TITLE = "Stand-in song of the test"  # likewise
ROAD = "Stand-in road"


def main():
    a = argparse.ArgumentParser()
    a.add_argument("--socket", required=True)
    a.add_argument("--script", required=True)
    a.add_argument("--log", required=True)
    a.add_argument("--hello", type=int, default=1, help="the version said in hello")
    args = a.parse_args()

    steps = yaml.safe_load(open(args.script)) or []
    size = (1280, 720)
    for s in steps:
        m = re.search(r"(\d+)x(\d+)", str(s.get("file", ""))) if s.get("do") == "video" else None
        if m:
            size = (int(m[1]), int(m[2]))
            break

    log = open(args.log, "a", buffering=1)

    def note(**kv):
        log.write(json.dumps(kv) + "\n")

    if os.path.exists(args.socket):
        os.unlink(args.socket)
    srv = socket.socket(socket.AF_UNIX, socket.SOCK_SEQPACKET)
    srv.bind(args.socket)
    srv.listen(1)
    print("listening", flush=True)
    conn, _ = srv.accept()

    def send(event):
        conn.send(json.dumps(event).encode())
        note(sent=event)

    send({"event": "hello", "version": args.hello})
    start = time.monotonic()
    focus_id = 0
    waiting = {}     # focus id -> the engine's deadline
    over = []        # the session was ended by the manager: the rest of the script is not played
    i = 0

    def take(timeout):
        """The manager's commands that come within `timeout` seconds; the engine's defaults at their time."""
        end = time.monotonic() + timeout
        while True:
            now = time.monotonic()
            for fid, until in list(waiting.items()):
                if until <= now:
                    del waiting[fid]
                    note(focus_default=fid)
            left = end - now
            if left <= 0:
                return
            soon = min([left] + [u - now for u in waiting.values()])
            r, _, _ = select.select([conn], [], [], max(soon, 0))
            if not r:
                continue
            data = conn.recv(65536)
            if not data:
                note(closed=True)
                sys.exit(0)
            cmd = json.loads(data)
            note(got=cmd)
            if cmd.get("command") == "focus_reply":
                if waiting.pop(cmd.get("id"), None) is None:
                    note(late_reply=cmd.get("id"))   # after the default, or of no request: the engine drops it
            elif cmd.get("command") == "end":
                send({"event": "ended", "why": "person"})
                over.append(True)
            elif cmd.get("command") == "connect":
                send({"event": "attached", "transport": "usb"})
                send({"event": "negotiating"})
                send({"event": "session", "phone": LABEL, "width": size[0], "height": size[1]})

    while i < len(steps):
        s = steps[i]
        take(max(0.0, start + float(s.get("at", 0)) - time.monotonic()))
        if over:
            break
        do = s["do"]
        if do == "session_start":
            send({"event": "attached", "transport": "usb"})
            send({"event": "negotiating"})
            send({"event": "session", "phone": LABEL, "width": size[0], "height": size[1]})
        elif do == "focus":
            focus_id += 1
            waiting[focus_id] = time.monotonic() + 0.5
            send({"event": "focus", "id": focus_id, "kind": s["kind"], "request": s["request"]})
        elif do == "status":
            channel, text = s["channel"], s.get("text", "")
            if channel == "media":
                send({"event": "now_playing", "title": TITLE, "artist": "", "playing": "PLAYING" in text})
            elif channel == "navigation":
                send({"event": "next_turn", "guiding": True, "road": ROAD, "distance_m": 300, "turn": 1})
            elif channel == "phone":
                send({"event": "calling", "on": "calls" in text})
        elif do == "session_end":
            send({"event": "ended", "why": "phone"})
            send({"event": "detached"})
        elif do == "crash":
            note(crash=True)
            conn.close()
            os._exit(137)
        elif do == "bridge":
            send(s["event"])
        elif do == "raw":
            conn.send(s["text"].encode())
            note(raw=s["text"])
        i += 1
    note(script_over=True)
    while True:
        take(3600)


if __name__ == "__main__":
    main()
