#!/usr/bin/python3 -I
"""The bridge between the stand-in engine and stubs of the manager and the view, with a private PipeWire for the sound.
GPL-3.0-or-later (ivx-android-auto-plugin, LICENSE).

    bridge_test.py --bridge BIN --standin BIN --clips DIR --scripts DIR [CASE ...]

Each case starts its own world: a PipeWire daemon of its own on a private runtime folder (the cases about sound), the
bridge, and the stand-in playing a script of tests/scripts/ over a shared memory of its own name. The manager's stub
speaks ../apps/AndroidAutoPlugin/BRIDGE.md, the view's stub FRAMES.md. BRIDGE_CASE in the environment runs one case
(tests/controls.py). Every name, song and road here is made up.
"""
import argparse
import grp
import json
import os
import pwd
import shutil
import signal
import socket
import subprocess
import sys
import tempfile
import time
import traceback

CASES = {}


def case(f):
    CASES[f.__name__] = f
    return f


class Failed(Exception):
    pass


def check(cond, what):
    if not cond:
        raise Failed(what)


PIPEWIRE_CONF = """
context.properties = { core.daemon = true core.name = pipewire-0 support.dbus = false mem.mlock-all = false log.level = 1
                       default.clock.rate = 48000 }
context.spa-libs = { audio.convert.* = audioconvert/libspa-audioconvert support.* = support/libspa-support }
context.modules = [
    { name = libpipewire-module-protocol-native }
    { name = libpipewire-module-access }
    { name = libpipewire-module-metadata }
    { name = libpipewire-module-spa-node-factory }
    { name = libpipewire-module-client-node }
    { name = libpipewire-module-adapter }
]
context.objects = [
    { factory = spa-node-factory args = { factory.name = support.node.driver node.name = Dummy-Driver priority.driver = 20000 } }
    { factory = adapter args = { factory.name = support.null-audio-sink node.name = test-null media.class = Audio/Sink audio.position = [ FL FR ] } }
]
"""


class Manager:
    """The manager's side of the control socket (BRIDGE.md)."""

    def __init__(self, path, timeout=8.0):
        self.events = []      # (time, event)
        self.closed = False
        end = time.monotonic() + timeout
        while True:
            try:
                self.s = socket.socket(socket.AF_UNIX, socket.SOCK_SEQPACKET)
                self.s.connect(path)
                break
            except OSError:
                self.s.close()
                if time.monotonic() > end:
                    raise Failed("the bridge's control socket is not there")
                time.sleep(0.1)
        self.send(command="hello", version=1)
        self.send(command="car", driving=True, night=False)

    def send(self, **command):
        self.s.send(json.dumps(command).encode())

    def pump(self, seconds):
        end = time.monotonic() + seconds
        while not self.closed:
            left = end - time.monotonic()
            if left <= 0:
                return
            self.s.settimeout(left)
            try:
                data = self.s.recv(65536)
            except socket.timeout:
                return
            except OSError:
                data = b""
            if not data:
                self.closed = True
                return
            self.events.append((time.monotonic(), json.loads(data)))

    def wait(self, seconds, **match):
        """The first event (from all heard) with these fields, waiting up to seconds for it."""
        end = time.monotonic() + seconds
        while True:
            for t, e in self.events:
                if all(e.get(k) == v for k, v in match.items()):
                    return e
            left = end - time.monotonic()
            if left <= 0 or self.closed:
                return None
            self.pump(min(left, 0.1))

    def named(self, name):
        return [e for _, e in self.events if e.get("event") == name]


def usable_group():
    """A group of the test's user, not its first, that a file can be given to (a sandbox may leave none): the frame socket
    is given to it, as to the System UI's on the car. Else its first."""
    with tempfile.NamedTemporaryFile() as f:
        for g in os.getgroups():
            if g == os.getgid():
                continue
            try:
                os.chown(f.name, -1, g)
                return g
            except OSError:
                pass
    return os.getgid()


GROUP = usable_group()


class View:
    """The view's side of the frame socket (FRAMES.md)."""

    def __init__(self, path, timeout=5.0):
        self.frames = []   # (time, header, the memory's size)
        end = time.monotonic() + timeout
        while True:
            try:
                self.s = socket.socket(socket.AF_UNIX, socket.SOCK_SEQPACKET)
                self.s.connect(path)
                break
            except OSError:
                self.s.close()
                if time.monotonic() > end:
                    raise Failed("the bridge's frame socket is not there")
                time.sleep(0.1)

    def pump(self, seconds):
        end = time.monotonic() + seconds
        while True:
            left = end - time.monotonic()
            if left <= 0:
                return
            self.s.settimeout(left)
            try:
                msg, fds, _, _ = socket.recv_fds(self.s, 65536, 4)
            except socket.timeout:
                return
            if not msg:
                return
            size = -1
            for fd in fds:
                size = os.fstat(fd).st_size
                os.close(fd)
            self.frames.append((time.monotonic(), json.loads(msg), size))

    def touch(self, **t):
        self.s.send(json.dumps(t).encode())

    def close(self):
        self.s.close()


class World:
    def __init__(self, args, script, pipewire=False, video="800x480", standin_env=None, microphone=None, view_user=None, margins=None, sink_args=None):
        self.args = args
        self.dir = tempfile.mkdtemp(prefix="ivx-prj-", dir="/tmp")   # a unix socket's path must stay short
        self.name = "ivx_prj_bridge_test_%d_%d" % (os.getpid(), int(time.monotonic() * 1000) % 100000)
        self.env = dict(os.environ, IVX_AA_TRANSPORT_NAME=self.name)
        for k in ("IVX_AA_CERT_FILE", "IVX_AA_KEY_FILE"):
            self.env.pop(k, None)
        self.pw = None
        if pipewire:
            run = os.path.join(self.dir, "pw")
            os.mkdir(run)
            conf = os.path.join(self.dir, "pipewire.conf")
            with open(conf, "w") as f:
                f.write(PIPEWIRE_CONF)
            self.env.update(PIPEWIRE_RUNTIME_DIR=run, PIPEWIRE_REMOTE="pipewire-0", XDG_RUNTIME_DIR=run)
            self.pw = subprocess.Popen(["pipewire", "-c", conf], env=self.env, stdout=subprocess.DEVNULL, stderr=open(os.path.join(self.dir, "pw.log"), "w"))
            for _ in range(50):
                if os.path.exists(os.path.join(run, "pipewire-0")):
                    break
                time.sleep(0.1)
            check(os.path.exists(os.path.join(run, "pipewire-0")), "the private PipeWire did not start")
        self.control = os.path.join(self.dir, "bridge.sock")
        self.framesock = os.path.join(self.dir, "frames.sock")
        sink = ["--audio-sink", "pipewiresink", "--audio-source", "pipewiresrc"] if pipewire else \
               ["--audio-sink", "fakesink", "--audio-source", microphone or "audiotestsrc is-live=true wave=silence"]
        if sink_args:
            sink = sink_args(self.dir)
        self.bridge_log = os.path.join(self.dir, "bridge.log")
        # The frame socket's group: one of the test's user other than its own, so that giving it is seen; its view's user
        self.group = grp.getgrgid(GROUP).gr_name
        extra = ["--margins", margins] if margins else []
        self.bridge = subprocess.Popen([args.bridge, "--control", self.control, "--frames", self.framesock, "--video", video,
                                        "--frames-group", self.group, "--view-user", view_user or pwd.getpwuid(os.getuid()).pw_name,
                                        "--heartbeat-loss", "1500"] + extra + sink,
                                       env=self.env, stdout=subprocess.DEVNULL, stderr=open(self.bridge_log, "w"))
        senv = dict(self.env)
        senv.update(standin_env or {})
        self.standin_log = os.path.join(self.dir, "standin.log")
        self.standin = subprocess.Popen([args.standin, os.path.join(args.scripts, script), "--clips", args.clips],
                                        env=senv, stdout=open(self.standin_log, "w"), stderr=subprocess.STDOUT)

    def nodes(self):
        """The bridge's streams in the private PipeWire graph: their ivx.prj.role and media.role."""
        out = subprocess.run(["pw-dump"], env=self.env, capture_output=True, text=True, timeout=10).stdout
        found = []
        for o in json.loads(out or "[]"):
            props = (o.get("info") or {}).get("props") or {}
            if o.get("type", "").endswith("Node") and "ivx.prj.role" in props:
                found.append((props["ivx.prj.role"], props.get("media.role")))
        return found

    def wait_nodes(self, want, seconds=3.0):
        end = time.monotonic() + seconds
        while True:
            got = sorted(r for r, _ in self.nodes())
            if got == sorted(want) or time.monotonic() > end:
                return got
            time.sleep(0.2)

    def standin_events(self):
        out = []
        for line in open(self.standin_log, errors="replace"):
            try:
                out.append(json.loads(line))
            except ValueError:
                pass
        return out

    def bridge_text(self):
        return open(self.bridge_log, errors="replace").read()

    def close(self):
        for p in (self.standin, self.bridge, self.pw):
            if p and p.poll() is None:
                p.terminate()
                try:
                    p.wait(5)
                except subprocess.TimeoutExpired:
                    p.kill()
                    p.wait()
        self.final_bridge_log = self.bridge_text() if os.path.exists(self.bridge_log) else ""
        if os.environ.get("BRIDGE_VERBOSE"):
            sys.stderr.write("--- bridge log\n" + self.final_bridge_log[-4000:])
        for f in os.listdir("/dev/shm"):
            if f.startswith(self.name):
                os.unlink(os.path.join("/dev/shm", f))
        shutil.rmtree(self.dir, ignore_errors=True)


def session(m, seconds=6.0):
    e = m.wait(seconds, event="session")
    check(e is not None, "no session event")
    return e


@case
def frames_decoded_at_their_size(args):
    """The 800x480 clip, decoded, at the view socket: frames of its size, the generation the manager gave."""
    w = World(args, "frames.yaml")
    try:
        m = Manager(w.control)
        v = View(w.framesock)
        s = session(m)
        check(s["width"] == 800 and s["height"] == 480, "session size %r" % s)
        m.send(command="present", generation=1, shown="full", frames=True, width=800, height=480)
        v.pump(4.0)
        check(len(v.frames) >= 30, "only %d frames in four seconds" % len(v.frames))
        check(all(h["crop_x"] == 0 and h["crop_y"] == 0 and h["crop_width"] == h["width"] and h["crop_height"] == h["height"]
                  for _, h, _ in v.frames), "a crop without margins")
        for _, h, size in v.frames:
            check(h["width"] == 800 and h["height"] == 480, "a frame of %dx%d" % (h["width"], h["height"]))
            check(h["generation"] == 1, "a frame of generation %r" % h["generation"])
            check(h["memory"] == "memfd" and h["stride"] >= 800 * 4 and size >= h["stride"] * 480 and size == h["size"],
                  "a frame's memory: %r, %d bytes" % (h, size))
        seq = [h["frame"] for _, h, _ in v.frames]
        check(seq == sorted(seq), "frames out of order")
    finally:
        w.close()


@case
def frames_of_the_larger_size(args):
    """The 1280x720 clip asked at 1280x720: the session and the frames say so."""
    w = World(args, "frames-1280.yaml", video="1280x720")
    try:
        m = Manager(w.control)
        v = View(w.framesock)
        s = session(m)
        check(s["width"] == 1280 and s["height"] == 720, "session size %r" % s)
        m.send(command="present", generation=1, shown="full", frames=True, width=1280, height=720)
        v.pump(3.0)
        check(len(v.frames) >= 20, "only %d frames" % len(v.frames))
        check(all(h["width"] == 1280 and h["height"] == 720 for _, h, _ in v.frames), "a frame of another size")
    finally:
        w.close()


@case
def no_frames_without_the_full_face(args):
    """A simple face, the card, and a withdrawn picture get no frames (AA-T01)."""
    w = World(args, "frames.yaml")
    try:
        m = Manager(w.control)
        v = View(w.framesock)
        session(m)
        m.send(command="present", generation=1, shown="simple", frames=False, width=455, height=400)
        v.pump(1.0)
        check(not v.frames, "%d frames to the simple face" % len(v.frames))
        m.send(command="present", generation=1, shown="full", frames=True, width=800, height=480)
        v.pump(1.0)
        check(v.frames, "no frames to the full face")
        m.send(command="withdraw", generation=1)
        v.pump(0.3)
        n = len(v.frames)
        v.pump(1.0)
        check(len(v.frames) == n, "%d frames after withdraw" % (len(v.frames) - n))
    finally:
        w.close()


@case
def an_old_generation_is_never_sent(args):
    """The phone goes and comes back: the last session's generation shows nothing, the new one's shows (CON-T08)."""
    w = World(args, "two-sessions.yaml")
    try:
        m = Manager(w.control)
        v = View(w.framesock)
        session(m)
        m.send(command="present", generation=1, shown="full", frames=True, width=800, height=480)
        v.pump(1.5)
        check(v.frames and all(h["generation"] == 1 for _, h, _ in v.frames), "no frames of the first session")
        check(m.wait(4.0, event="detached") is not None, "the phone did not go")
        v.pump(0.5)              # what the first session sent before it ended, still in the socket
        mark = len(v.frames)
        m.events.clear()
        session(m)
        m.send(command="present", generation=1, shown="full", frames=True, width=800, height=480)   # the old one's
        v.pump(1.0)
        late = v.frames[mark:]
        check(not late, "%d frames after the old generation's present" % len(late))
        m.send(command="present", generation=2, shown="full", frames=True, width=800, height=480)
        v.pump(1.5)
        new = [h for _, h, _ in v.frames[mark:]]
        check(new, "no frames of the second session")
        check(all(h["generation"] == 2 for h in new), "a frame of generation 1 in the second session")
    finally:
        w.close()


@case
def touch_scaled_and_another_generation_dropped(args):
    """The view's touch in its own size, scaled to the engine's 0..1; a touch of another generation goes nowhere."""
    w = World(args, "frames.yaml")
    try:
        m = Manager(w.control)
        v = View(w.framesock)
        session(m)
        m.send(command="present", generation=1, shown="full", frames=True, width=1000, height=500)
        v.pump(1.0)
        v.touch(generation=1, x=250, y=125, pointer=0, action="down")
        v.touch(generation=7, x=10, y=10, pointer=0, action="move")
        v.touch(generation=1, x=1000, y=500, pointer=0, action="up")
        v.pump(1.0)
        got = [e for e in w.standin_events() if e.get("event") == "touch_received"]
        check(len(got) == 2, "%d touches reached the engine" % len(got))
        check(abs(got[0]["x"] - 0.25) < 1e-3 and abs(got[0]["y"] - 0.25) < 1e-3 and got[0]["action"] == 0, "first touch %r" % got[0])
        check(abs(got[1]["x"] - 1.0) < 1e-3 and abs(got[1]["y"] - 1.0) < 1e-3 and got[1]["action"] == 1, "second touch %r" % got[1])
    finally:
        w.close()


@case
def a_role_stream_by_its_lease(args):
    """A role's PipeWire stream is there while its lease is held and gone when it is lost (PRJ-T03); never before."""
    w = World(args, "sound.yaml", pipewire=True)
    try:
        m = Manager(w.control)
        session(m)
        time.sleep(1.0)
        check(w.wait_nodes([], 0.5) == [], "a stream without a lease: %r" % w.nodes())
        m.send(command="lease", generation=1, role="media", lease="granted")
        got = w.wait_nodes(["media"])
        check(got == ["media"], "streams with the media lease: %r" % got)
        check(("media", "Music") in w.nodes(), "media's stream without its media.role: %r" % w.nodes())
        m.send(command="lease", generation=1, role="guidance", lease="ducked")
        check(w.wait_nodes(["guidance", "media"]) == ["guidance", "media"], "ducked guidance has no stream")
        m.send(command="lease", generation=1, role="media", lease="lost")
        check(w.wait_nodes(["guidance"]) == ["guidance"], "media's stream after its lease was lost: %r" % w.nodes())
        # Each stream by the audio service's role, or the policy keeps it muted: the assistant is a Call too
        for role in ("system", "call", "assistant"):
            m.send(command="lease", generation=1, role=role, lease="granted")
        want = ["assistant", "call", "guidance", "microphone", "system"]
        check(w.wait_nodes(want) == want, "streams %r" % w.nodes())
        # the microphone's capture opens with the call and the assistant: a Call as well
        check(sorted(w.nodes()) == [("assistant", "Call"), ("call", "Call"), ("guidance", "Navigation"), ("microphone", "Call"), ("system", "System")],
              "the streams' media.role: %r" % w.nodes())
    finally:
        w.close()


@case
def a_role_stream_by_its_process(args):
    """With pw-play and pw-record, each stream is a process of its own: started with its role's format, media.role and
    properties when its lease is held, its sound on its stdin, and ended when the lease is lost; the microphone's too.
    A stand-in program here (the host's PipeWire may have no raw mode)."""
    def fakes(d):
        procs = os.path.join(d, "procs")
        os.makedirs(procs)
        for name in ("pw-play", "pw-record"):
            path = os.path.join(d, name)
            with open(path, "w") as f:
                f.write('#!/bin/sh\nprintf "%%s\\n" "$@" > "%s/$$.args"\n' % procs +
                        ('exec cat > "%s/$$.pcm"\n' % procs if name == "pw-play" else 'exec sleep 600\n'))
            os.chmod(path, 0o755)
        return ["--audio-sink", os.path.join(d, "pw-play"), "--audio-source", os.path.join(d, "pw-record")]
    w = World(args, "sound.yaml", sink_args=fakes)
    procs = os.path.join(w.dir, "procs")
    def alive():
        out = {}
        for f in os.listdir(procs):
            if f.endswith(".args") and os.path.exists("/proc/" + f[:-5]):
                with open("/proc/%s/stat" % f[:-5]) as s:
                    if s.read().split(") ")[1][0] == "Z":
                        continue
                a = open(os.path.join(procs, f)).read().split("\n")
                out[a[a.index("--media-role") + 1] + " " + [x for x in a if x.startswith("{")][0].split('node.name = "')[1].split('"')[0]] = a
        return out
    def wait(want, within=5.0):
        end = time.time() + within
        while time.time() < end and sorted(alive()) != want:
            time.sleep(0.1)
        return sorted(alive())
    try:
        m = Manager(w.control)
        session(m)
        time.sleep(1.0)
        check(wait([], 0.5) == [], "a process without a lease: %r" % alive())
        m.send(command="lease", generation=1, role="media", lease="granted")
        check(wait(["Music ivx-prj-media"]) == ["Music ivx-prj-media"], "the media lease: %r" % alive())
        a = alive()["Music ivx-prj-media"]
        check("--raw" in a and a[a.index("--rate") + 1] == "48000" and a[a.index("--channels") + 1] == "2" and a[-2] == "-",
              "media's process asked %r" % a)
        m.send(command="lease", generation=1, role="assistant", lease="granted")
        check(wait(["Call ivx-prj-assistant", "Call ivx-prj-microphone", "Music ivx-prj-media"]) ==
              ["Call ivx-prj-assistant", "Call ivx-prj-microphone", "Music ivx-prj-media"], "the assistant and its microphone: %r" % alive())
        m.send(command="lease", generation=1, role="media", lease="lost")
        m.send(command="lease", generation=1, role="assistant", lease="lost")
        check(wait([]) == [], "processes after the leases were lost: %r" % alive())
    finally:
        w.close()


@case
def microphone_for_the_call_and_the_assistant(args):
    """The microphone reaches the engine while the call or the assistant holds the sound, and only then. The source is
    a test tone here (no session manager links a PipeWire capture on the host); the gate is the bridge's."""
    w = World(args, "sound.yaml", microphone="audiotestsrc is-live=true wave=sine")
    try:
        def heard():
            return len([e for e in w.standin_events() if e.get("event") == "microphone_received"])
        m = Manager(w.control)
        session(m)
        m.send(command="lease", generation=1, role="media", lease="granted")
        m.send(command="lease", generation=1, role="guidance", lease="granted")
        m.pump(1.0)
        check(heard() == 0, "%d microphone messages with media and guidance" % heard())
        m.send(command="lease", generation=1, role="call", lease="granted")
        m.pump(1.0)
        during = heard()
        check(during >= 10, "only %d microphone messages in the call" % during)
        m.send(command="lease", generation=1, role="call", lease="lost")
        m.pump(0.3)
        after = heard()
        m.pump(1.0)
        check(heard() == after, "%d microphone messages after the call" % (heard() - after))
        m.send(command="lease", generation=1, role="assistant", lease="granted")
        m.pump(1.0)
        check(heard() > after, "no microphone for the assistant")
    finally:
        w.close()


@case
def the_view_closes_and_the_session_goes_on(args):
    """The view's socket closed in the middle: the session goes on, and a view that comes back gets frames again."""
    w = World(args, "frames.yaml")
    try:
        m = Manager(w.control)
        v = View(w.framesock)
        session(m)
        m.send(command="present", generation=1, shown="full", frames=True, width=800, height=480)
        v.pump(1.0)
        check(v.frames, "no frames before the view closed")
        v.close()
        m.pump(1.0)
        check(not m.named("ended") and not m.closed, "the session ended with the view")
        check(w.bridge.poll() is None, "the bridge ended with the view")
        v2 = View(w.framesock)
        v2.pump(1.0)
        check(v2.frames, "no frames to the view that came back")
    finally:
        w.close()


@case
def the_engine_killed(args):
    """The engine killed in a session (its heartbeat stops): the manager hears ended(engine), the bridge ends with 3."""
    w = World(args, "killed.yaml")
    try:
        m = Manager(w.control)
        session(m)
        e = m.wait(6.0, event="ended")
        check(e is not None and e.get("why") == "engine", "ended: %r" % e)
        m.pump(2.0)
        check(m.closed, "the control socket stayed open")
        try:
            code = w.bridge.wait(3)
        except subprocess.TimeoutExpired:
            code = None
        check(code == 3, "the bridge ended with %r" % code)
    finally:
        w.close()


@case
def no_credential_end_to_end(args):
    """The engine has no head unit credential (patch 0009, the stand-in as the engine): NO_CREDENTIAL, no session;
    with the two files there, the session comes. The files are empty and made here: no key anywhere."""
    w = World(args, "attach.yaml", standin_env={"IVX_AA_CERT_FILE": "/nonexistent/hu.crt", "IVX_AA_KEY_FILE": "/nonexistent/hu.key"})
    try:
        m = Manager(w.control)
        check(m.wait(5.0, event="ended", why="no_credential") is not None, "no ended(no_credential) at start")
        check(m.wait(3.0, event="attached") is not None, "the phone was not reported")
        m.pump(1.0)
        check(len([e for e in m.named("ended") if e.get("why") == "no_credential"]) == 2, "the attached phone was not refused: %r" % m.events)
        check(not m.named("session"), "a session without a credential")
    finally:
        w.close()
    d = tempfile.mkdtemp(prefix="ivx-prj-cred-", dir="/tmp")
    try:
        for f in ("hu.crt", "hu.key"):
            open(os.path.join(d, f), "w").close()
        w = World(args, "attach.yaml", standin_env={"IVX_AA_CERT_FILE": os.path.join(d, "hu.crt"), "IVX_AA_KEY_FILE": os.path.join(d, "hu.key")})
        try:
            m = Manager(w.control)
            session(m)
            check(not [e for e in m.named("ended") if e.get("why") == "no_credential"], "no_credential with the files there")
        finally:
            w.close()
    finally:
        shutil.rmtree(d, ignore_errors=True)


@case
def nothing_of_the_phone_in_the_log(args):
    """The phone's label, songs, roads and callers reach the manager and never the bridge's log (AA-T05)."""
    w = World(args, "private.yaml")
    try:
        m = Manager(w.control)
        session(m)
        check(m.wait(3.0, event="now_playing", title="Marker-song-7731") is not None, "the song did not reach the manager")
        check(m.wait(2.0, event="next_turn", road="Marker-road-7731") is not None, "the road did not reach the manager")
        check(m.wait(2.0, event="calling", on=True) is not None, "the call did not reach the manager")
        m.send(command="end", generation=1)
        m.pump(1.0)
    finally:
        w.close()
    text = w.final_bridge_log
    check("phase" in text, "no bridge log")
    for secret in ("Marker-song-7731", "Marker-singer-7731", "Marker-app-7731", "Marker-road-7731", "Marker-caller-7731",
                   "+1-555-0177", "Stand-in phone"):
        check(secret not in text, "%r in the bridge's log" % secret)


@case
def focus_answered_through_the_manager(args):
    """The engine's focus request reaches the manager; its answer reaches the engine; one left unanswered gets the
    engine's own default."""
    w = World(args, "focus.yaml")
    try:
        m = Manager(w.control)
        session(m)
        a = m.wait(3.0, event="focus", kind="audio")
        check(a is not None, "no audio focus request")
        m.send(command="focus_reply", id=a["id"], state="AUDIO_FOCUS_STATE_GAIN")
        n = m.wait(3.0, event="focus", kind="nav")
        check(n is not None, "no nav focus request")
        m.pump(1.2)
        ev = w.standin_events()
        replies = [e for e in ev if e.get("event") == "focus_reply"]
        defaults = [e for e in ev if e.get("event") == "focus_default"]
        check(len(replies) == 1 and replies[0]["reply"].get("id") == a["id"], "replies %r" % replies)
        check(len(defaults) == 1 and defaults[0]["id"] == n["id"], "defaults %r" % defaults)
    finally:
        w.close()


@case
def media_key_reaches_the_engine(args):
    """The manager's media play and pause reach the engine as keys (engine patch 0012, D3); another session's does not."""
    w = World(args, "frames.yaml")
    try:
        m = Manager(w.control)
        session(m)
        m.send(command="media", generation=1, play=True)
        m.send(command="media", generation=3, play=True)
        m.send(command="media", generation=1, play=False)
        m.pump(1.0)
        got = [e.get("key") for e in w.standin_events() if e.get("event") == "key_received"]
        check(got == ["play", "pause"], "keys at the engine %r" % got)
    finally:
        w.close()


@case
def the_frame_socket_for_the_system_ui_alone(args):
    """The frame socket is the given group's, 0660; a view of another user than the given one is closed at once, logged as
    refused and with nothing more, and the view that was there keeps its frames."""
    d = tempfile.mkdtemp(prefix="ivx-prj-", dir="/tmp")
    try:   # a group that is not there: the bridge does not start
        r = subprocess.run([args.bridge, "--control", os.path.join(d, "c"), "--frames", os.path.join(d, "f"), "--frames-group",
                            "ivx-no-such-group", "--audio-sink", "fakesink", "--audio-source", "fakesrc"], capture_output=True, text=True, timeout=10)
        check(r.returncode == 2 and "no group ivx-no-such-group" in r.stderr, "it started without its group: %d %r" % (r.returncode, r.stderr[-200:]))
        # a view user that is nobody: the bridge does not start either, so a wrong name shows at once
        r = subprocess.run([args.bridge, "--control", os.path.join(d, "c"), "--frames", os.path.join(d, "f"), "--frames-group", grp.getgrgid(GROUP).gr_name,
                            "--view-user", "ivx-no-such-user", "--audio-sink", "fakesink", "--audio-source", "fakesrc"], capture_output=True, text=True, timeout=10)
        check(r.returncode == 2 and "no user ivx-no-such-user" in r.stderr, "it started without its view's user: %d %r" % (r.returncode, r.stderr[-200:]))
    finally:
        shutil.rmtree(d)
    w = World(args, "frames.yaml")
    try:
        Manager(w.control)   # the bridge is up: both sockets are there
        st = os.stat(w.framesock)
        check(st.st_gid == GROUP and (st.st_mode & 0o777) == 0o660, "the frame socket is %d, %o" % (st.st_gid, st.st_mode & 0o777))
        if GROUP == os.getgid():   # Bazel's sandbox leaves the user one group: its control runs outside it (controls.py)
            print("    note: no second group here; the socket's group was not seen to change", flush=True)
    finally:
        w.close()
    w = World(args, "frames.yaml", view_user="nobody")
    try:
        m = Manager(w.control)
        v = View(w.framesock)
        session(m)
        m.send(command="present", generation=1, shown="full", frames=True, width=800, height=480)
        v.s.settimeout(2.0)
        try:
            closed = v.s.recv(65536) == b""
        except (socket.timeout, OSError):
            closed = False
        check(closed, "a view of another user was kept")
        time.sleep(0.5)
        log = w.bridge_text()
        check(log.count("a view refused") == 1 and "view connected" not in log, "the bridge's log: %r" % log[-400:])
        check(str(os.getuid()) not in log.split("a view refused")[1].splitlines()[0], "the refusal says more than that")
    finally:
        w.close()


@case
def frames_cropped_to_the_margins_and_touch_inside(args):
    """1280x720 with margins 0x320 (IVX-PRJ-001 §6.2): every frame says to show 1280x400 from row 160; a touch across the
    view's 1280x400 reaches the engine in the whole video's 0..1, the touchscreen offered being 1280x720 (IVX_AA_TOUCH unset: ui, the picture's own pixels)."""
    w = World(args, "frames-1280.yaml", video="1280x720", margins="0x320")
    try:
        m = Manager(w.control)
        v = View(w.framesock)
        session(m)
        m.send(command="present", generation=1, shown="full", frames=True, width=1280, height=400)
        v.pump(3.0)
        check(len(v.frames) >= 10, "only %d frames" % len(v.frames))
        crops = {(h["crop_x"], h["crop_y"], h["crop_width"], h["crop_height"]) for _, h, _ in v.frames}
        check(crops == {(0, 160, 1280, 400)}, "crops %r" % crops)
        v.touch(generation=1, x=640, y=200, pointer=0, action="down")
        v.touch(generation=1, x=0, y=0, pointer=0, action="up")
        v.pump(1.0)
        got = [e for e in w.standin_events() if e.get("event") == "touch_received"]
        check(len(got) == 2, "%d touches reached the engine" % len(got))
        check(abs(got[0]["x"] - 0.5) < 1e-3 and abs(got[0]["y"] - 200 / 720) < 1e-3, "the middle at %r: row 200 of the picture" % got[0])
        check(abs(got[1]["x"]) < 1e-3 and abs(got[1]["y"]) < 1e-3, "the top left at %r: the picture's own top left on the whole video's touchscreen (ui, the default)" % got[1])
    finally:
        w.close()


# ---- the connection's states (README.md): AA-S02, S04, S05, and the stop -------------------------------------------

def frames_of(v, generation):
    return [h for _, h, _ in v.frames if h["generation"] == generation]


def engine_controls(w):
    return [e.get("action") for e in w.standin_events() if e.get("event") == "control_received" and e.get("action") != "get_devices"
            and e.get("action") != "get_credential"]


@case
def a_drop_is_taken_again(args):
    """AA-S04: the session ends by itself with the phone still listed: ended(phone), never declined; connect_device after
    1 s, a new session, and the next generation's picture (the phone's new codec configuration decoded)."""
    w = World(args, "drop.yaml")
    try:
        m = Manager(w.control)
        v = View(w.framesock)
        session(m)
        m.send(command="present", generation=1, shown="full", frames=True, width=800, height=480)
        v.pump(1.0)
        check(frames_of(v, 1), "no frames before the drop")
        e = m.wait(4.0, event="ended")
        check(e is not None and e.get("why") == "phone", "ended: %r" % e)
        dropped = time.monotonic()
        mark = [x for _, x in m.events].index(e)
        first = len(m.named("session"))
        end = time.monotonic() + 4.0
        while len(m.named("session")) == first and time.monotonic() < end:
            m.pump(0.05)
        took = time.monotonic() - dropped
        check(len(m.named("session")) == first + 1, "no session after the drop")
        check(0.8 < took < 3.0, "the session came back after %.1f s" % took)
        after = [x.get("event") for _, x in m.events][mark:]
        check(after == ["ended", "attached", "negotiating", "session"], "after the drop the manager heard %r" % after)
        m.send(command="present", generation=2, shown="full", frames=True, width=800, height=480)
        v.pump(1.5)
        check(len(frames_of(v, 2)) >= 10, "only %d frames of the second session" % len(frames_of(v, 2)))
        text = w.bridge_text()
        check("declined" not in text, "declined after a drop: %r" % text[-600:])
        check(engine_controls(w) == ["connect_device"], "the engine was told %r" % engine_controls(w))
    finally:
        w.close()


@case
def the_persons_end_then_connect(args):
    """AA-S02: the person's End: disconnect_device; the engine's reset takes the phone off the list and back, which takes
    nothing; the manager's connect makes a new session, with the next generation's picture, without unplugging."""
    w = World(args, "end-connect.yaml")
    try:
        m = Manager(w.control)
        v = View(w.framesock)
        session(m)
        m.send(command="present", generation=1, shown="full", frames=True, width=800, height=480)
        v.pump(1.0)
        m.send(command="end", generation=1)
        check(m.wait(2.0, event="ended", why="person") is not None, "no ended(person)")
        m.events.clear()
        m.pump(3.0)
        check(not m.events, "after the End the manager heard %r" % [e for _, e in m.events])
        ev = [e.get("event") for e in w.standin_events()]
        check("phone_back" in ev, "the stand-in's phone did not come back after its reset")
        check(engine_controls(w) == ["disconnect_device"], "the engine was told %r" % engine_controls(w))
        mark = len(v.frames)
        m.send(command="connect")
        session(m, 4.0)
        check(m.named("attached"), "no attached after connect")
        m.send(command="present", generation=2, shown="full", frames=True, width=800, height=480)
        v.pump(1.5)
        new = [h for _, h, _ in v.frames[mark:]]
        check(len(new) >= 10 and all(h["generation"] == 2 for h in new), "frames after connect: %d" % len(new))
        check(engine_controls(w) == ["disconnect_device", "connect_device"], "the engine was told %r" % engine_controls(w))
    finally:
        w.close()


@case
def a_new_bridge_asks_a_fresh_session(args):
    """AA-S05: the phone connected before the bridge (the first list has it connected): the bridge asks the engine for a
    fresh session (disconnect_device, then connect_device when it is listed again) and the picture comes, generation 1."""
    w = World(args, "fresh.yaml")
    try:
        m = Manager(w.control)
        v = View(w.framesock)
        session(m, 8.0)
        m.send(command="present", generation=1, shown="full", frames=True, width=800, height=480)
        v.pump(1.5)
        check(len(frames_of(v, 1)) >= 10, "only %d frames of the fresh session" % len(frames_of(v, 1)))
        check(len(m.named("session")) == 1, "sessions %r" % m.named("session"))
        check(engine_controls(w) == ["disconnect_device", "connect_device"], "the engine was told %r" % engine_controls(w))
        starts = [e.get("session") for e in w.standin_events() if e.get("event") == "video_start"]
        check(starts and starts[-1] >= 2, "the phone's video was not started anew: %r" % starts)
    finally:
        w.close()


@case
def sigterm_ends_it_quickly(args):
    """SIGTERM (systemd's stop) in a session with streams open, unlinked in a PipeWire with no session manager: the bridge
    ends with 0 within 3 s, says so, and the manager sees its socket close."""
    w = World(args, "sound.yaml", pipewire=True)
    try:
        m = Manager(w.control)
        session(m)
        for role in ("media", "call", "system"):
            m.send(command="lease", generation=1, role=role, lease="granted")
        w.wait_nodes(["call", "media", "microphone", "system"])
        time.sleep(0.5)
        start = time.monotonic()
        w.bridge.send_signal(signal.SIGTERM)
        try:
            code = w.bridge.wait(10)
        except subprocess.TimeoutExpired:
            code = None
        took = time.monotonic() - start
        check(code == 0, "the bridge ended with %r after %.1f s" % (code, took))
        check(took < 3.0, "the bridge took %.1f s to end" % took)
        check("stopped by SIGTERM" in w.bridge_text(), "no word of the signal: %r" % w.bridge_text()[-400:])
        m.pump(0.5)
        check(m.closed, "the control socket stayed open")
    finally:
        w.close()


def main():
    a = argparse.ArgumentParser()
    a.add_argument("--bridge", required=True)
    a.add_argument("--standin", required=True)
    a.add_argument("--clips", required=True)
    a.add_argument("--scripts", required=True)
    a.add_argument("cases", nargs="*")
    args = a.parse_args()
    for k in ("bridge", "standin", "clips", "scripts"):
        setattr(args, k, os.path.abspath(getattr(args, k)))
    names = args.cases or ([os.environ["BRIDGE_CASE"]] if os.environ.get("BRIDGE_CASE") else list(CASES))
    # GStreamer scans every plugin of the machine into its registry the first time a process starts it: 5 to 6 s, more under
    # load, which the first case's 6 s wait for a session cannot also hold. The registry is made once here, in the test's
    # own folder, and every bridge of the run reads it.
    registry = os.path.join(os.environ.get("TEST_TMPDIR") or tempfile.gettempdir(), "ivx-prj-gst-registry-%d.bin" % os.getpid())
    os.environ["GST_REGISTRY"] = registry
    start = time.monotonic()
    subprocess.run(["gst-inspect-1.0", "coreelements"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=120)
    print("GStreamer's registry made in %.1f s" % (time.monotonic() - start), flush=True)
    failed = 0
    for n in names:
        start = time.monotonic()
        try:
            CASES[n](args)
            print("PASS %s (%.1f s)" % (n, time.monotonic() - start), flush=True)
        except Exception as e:   # a failed check, or the world did not come up
            failed += 1
            print("FAIL %s: %s" % (n, e), flush=True)
            if not isinstance(e, Failed):
                traceback.print_exc()
    if os.path.exists(registry):
        os.unlink(registry)
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
