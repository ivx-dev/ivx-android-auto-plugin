# ivx-prj-bridge

The engine's frontend (IVX-PRJ-001 §3), GPL-3.0-or-later. A Bazel module of its own, as `../engine` and `../standin` are,
because it links the engine's transport. Nothing of it is linked into the manager (`../apps`, Apache-2.0).

| side | what | where it is written down |
|---|---|---|
| the engine | OpenAutoTransport side B over the shared memory IVX_AA_TRANSPORT_NAME names: the configuration, the device list, focus, status, the credential (0009), the heartbeat (0010); video, the four sound streams, the microphone, touch, the car | `../engine/EVENTS.md` |
| the manager | the control socket, flat JSON | `../apps/AndroidAutoPlugin/BRIDGE.md` |
| the view | the frame socket: a frame's header and its memory as a file descriptor; touches back | `FRAMES.md` |
| PipeWire | one stream per role (media, guidance, system, call, assistant), only while its lease is held, never mixed here; the microphone only in the call and with the assistant | below |

## Running the tests

From `bridge/`, with the repository's pinned Bazel (`../scripts/bazel`, 9.1.0). `.bazelrc` disables downloads, so every
command names the same Bazel output root, `CACHE`, where the modules were fetched (on a new machine, fetch them once with
`--norepository_disable_download` added to the first command):

    CACHE=/path/to/your/bazel/output_root
    ../scripts/bazel --output_user_root="$CACHE" test --jobs=4 //:all
        # session_test, textformat_test, bridge_test (about 70 s; it makes GStreamer's registry once, first)
    BAZEL="../scripts/bazel --output_user_root=$CACHE" BAZEL_FLAGS=--jobs=4 python3 -I tests/controls.py
        # each rule broken in turn, its case must fail: "controls: all hold" (one build each, about 15 minutes)
    tests/engine_check.sh ENGINE bazel-bin/ivx-prj-bridge
        # by hand, with the real engine built from engine/prepare.sh
    ../scripts/bazel --output_user_root="$CACHE" shutdown

`BAZEL` is the command with its startup options; `BAZEL_FLAGS` are options of `bazel test`. A control that names
"does not build" prints Bazel's first error lines under it.


    ivx-prj-bridge [--control PATH] [--frames PATH] [--frames-group GROUP] [--view-user USER]
                   [--video 800x480|1280x720|1920x1080] [--margins WxH] [--decoder ELEMENT]
                   [--convert DESCRIPTION] [--audio-sink ELEMENT] [--audio-source ELEMENT] [--heartbeat-loss MS]

`--frames-group` (ivx-projection) and `--view-user` (agl-driver, the System UI's user): whose the frame socket is and whose view it takes
(FRAMES.md). `--margins` (0x0): what the phone is told the car will not show, in all, even numbers; the frames' `crop`
says the rest. The test case of the socket's group sees the group change only where the test's user has a second group
it may give, which Bazel's sandbox leaves none of: its control runs outside the sandbox.

## What it does

- **The session.** The engine's device list becomes `attached`, `negotiating` and `session` for the manager. An available
  phone is connected (`connect_device`); a connected one is a session at once. The phone's label and device id go to the
  manager and never to the log. Its states and their times are below, "The connection's states".
- **The generation.** The manager counts the sessions. The first of its commands about a new session tells the bridge its
  number; commands, frames and touches of any other are dropped (CON-T08). A manager that connects again counts from 1
  again, and holds nothing until it says so.
- **The picture.** The phone's H.264 is decoded by GStreamer: `appsrc ! h264parse ! DECODER ! CONVERT ! appsink`.
  On the host the decoder is `avdec_h264` and CONVERT gives `BGRx`; on the target its hardware decoder, which may give
  dmabuf. The decoder runs through the whole session, so a picture is there as soon as the full face is given.
- **The sound.** Each role's stream is a `pipewiresink` of its own, with `media.role` as the audio service names its roles
  (Music, Navigation, System, Call; the phone's assistant and the microphone are Call too, else the policy keeps them muted), `node.name` `ivx-prj-ROLE`, `ivx.prj.role` and, when the manager gives one, the audio
  service's token as `ivx.aud.stream`. It exists only while the role's lease is granted or ducked; lost, it is gone at once
  (PRJ-T03). Ducking is the audio service's (§6.4). The phone's media stream plays on the assistant's role while the
  assistant holds the sound and media does not.
- **The microphone.** A `pipewiresrc` at 16 kHz mono into the transport, only while the call's or the assistant's lease
  is held. It runs on a thread of its own: PipeWire's source waits in its start until the graph links it, and the control
  plane never waits for that.
- **The car.** The manager's `car` goes to the engine as driving status and night mode, again at each session. Never a
  position (D2).
- **The stop.** SIGTERM or SIGINT ends the loop at once and the bridge with 0: the transport stopped, every pipeline to
  NULL (a sound stream still starting, which may wait for PipeWire's link, is left to its own thread), the sockets
  closed. That orderly part has 1.5 s; then the process ends anyway. A second signal ends it at once. (On the bench,
  27 December, systemd needed its 90 s kill.) The unit's `TimeoutStopSec=5` is the backstop.
- **The engine gone.** After 2 s without the engine's heartbeat (0010) the bridge tells the manager `ended(engine)` and ends
  with 3. Theia starts the engine and the bridge again; the manager's failure ends with the new bridge's `hello`.
- **No credential.** When the engine says it has no head unit credential (0009), the manager hears `ended(no_credential)`
  at once, and again for each phone that comes, which is not connected.

## The connection's states

The bridge's phases (`phase A -> B` in its journal), from the engine's device list (`../engine/EVENTS.md`; each entry is
`available`, `connecting` or `connected`, and the engine keeps a phone's id, `usb:BUS:PORT`, when it comes back):

| phase | what it is | left by |
|---|---|---|
| idle | no phone taken | a phone listed: `attached`, `negotiating` to the manager, `connect_device` → attached (a phone listed connected: session at once) |
| attached | `connect_device` sent, or due (a try), or a fresh session asked (S05) | `connected` → session; the entry gone → idle (`detached`); a try failed → the next try, or refused |
| session | the phone is connected | the person's `end` → declined; the session ending by itself → attached (a try) or idle when the entry is gone |
| declined | the person's End: `disconnect_device` sent, the phone not taken | the person's `connect` → attached; the phone unplugged → idle; a phone the engine connected by itself after its reset → session |
| refused | no credential (0009), or the tries given up | the phone unplugged → idle; `connect` (tries only) → attached |

The rules, each with the mission it serves and what of upstream it follows. Upstream is the engine's own docs
(`doc/DeviceManager.md` at engine/PIN) and its reference frontends, buzzcola3/OpenAutoBridge_Flutter (bb6006b) and
buzzcola3/OpenAutoFlutter_volvo_p1 (50b17fe), read on 27 December 2026; nothing of them is copied here.

1. **Declined is the person's alone** (S04). A session that ends by itself with the phone still listed (a USB read
   error, the pings' 3 s, the engine's `sessionEnded`: the entry goes back to `available`) is `ended(phone)`, and the
   bridge takes the phone again at once: `attached`, `negotiating` to the manager, `connect_device` after the try's wait.
   *Upstream:* its frontend never connects by itself (a person taps an available device); the tries are ours, for a car
   that has no person to tap.
2. **The tries** (S04). `connect_device` 1 s, then 3 s, then 10 s after each failure (`kRetryAfter`). A try fails when
   the engine goes from `connecting` back to `available`, or when it gives no session in 10 s (`kAttemptWait`; the
   engine says nothing when it cannot open the phone). After the third failed try the bridge gives up: `ended(transport)`,
   refused, until the phone is unplugged (the entry gone) or the person asks (`connect`). A session that lasted 60 s
   (`kSessionHeld`) starts the tries anew, so three failures count within about a minute. *Upstream:* none (see 1); the
   mission's own schedule (at once, 2 s, 5 s, 10 s, then every 30 s) became three tries and a word to the person, the
   coordinator's bounded form.
3. **The person's End** (S02). `end` with the session's generation (or, before a session, without one: the start under
   way is ended) sends `disconnect_device` and `ended(person)`; the manager is `disconnected`, not idle. *Upstream:* its
   Disconnect is `disconnect_device` for the connected device, and its picture stays hidden after it until Connect.
4. **The engine's reset is not an unplug** (S02, S03). After `disconnect_device` the engine takes the entry off its
   list and resets the phone's USB 200 ms later; the phone comes back, `available`, within a few seconds, on the same id.
   So within 5 s of the End (`kEndGrace`) the entry's leaving is not an unplug, and its coming back takes nothing. An
   entry gone at or after the grace, or gone within it and still gone at its end, is the unplug: `detached`, idle; a
   phone plugged in afterwards is taken as any. *Not told apart:* an unplug and a replug both within the first 5 s after
   Disconnect look like the reset and leave the phone declined (Connect takes it).
5. **Connect** (S02). The manager's `connect` (no generation: there is no session) in declined, or in refused after the
   tries: the phone taken at once if listed (`attached`, `negotiating`, `connect_device`), else `detached` (the reset
   under way: it is taken when it is listed again). *Upstream:* its Connect is `connect_device` for a device listed and
   neither connecting nor connected.
6. **A connected phone is shown** (S02). In declined, a phone the engine lists `connected` after its entry went away (the
   engine connected it by itself, e.g. an AOAP start that was under way) is a session: `detached`, then `attached`,
   `negotiating`, `session`. A `connected` from before the engine took the entry away is the old session's word.
   *Upstream:* its picture shows whenever a device is listed connected, its Disconnect notwithstanding.
7. **A bridge started mid-session** (S05). The first device list a bridge hears is the state it finds, not news. A phone
   connected in it has a session this bridge did not see begin: the video's codec configuration went before, and the
   decoder would stay black. The bridge asks the engine for a fresh session: `disconnect_device` (the engine resets the
   phone), then `connect_device` once the phone is listed again (`kFreshWait` 10 s, else `detached`); the manager hears
   `attached`, `negotiating`, then `session` with the new one. The engine offers nothing finer: its control actions are
   `get_devices`, `scan_devices`, `connect_device`, `disconnect_device` and `get_credential` (0009), and its
   `connect_device` on a connected phone stops the session and opens the phone again, which a still-claimed USB phone may
   refuse; the reset does not. A connected phone in a later list is a session at once. *Upstream:* its frontend takes the
   first list as the current state, not as arrivals.
8. **The list asked again** every 10 s (`get_devices`), so a change whose notice was missed is still seen. *Upstream:*
   its device panel asks every 10 s while it is open.

The manager's side of these (its `disconnected` phase, Connect, a focus before the session) is in
`../apps/AndroidAutoPlugin/BRIDGE.md`.

## Not here yet

- **Media keys.** The engine takes no key from its frontend, so the manager's `media` command is dropped with one log line.
  An engine patch for a key event is open.
- **The phone's status.** The engine's configuration from its frontend cannot declare the navigation, media and phone
  status services (ServiceConfig knows media sinks and sources, sensors, input and Bluetooth). A phone then sends no
  status, and `now_playing`, `next_turn` and `calling` stay empty. An engine patch to declare them is open; the bridge
  reads them already.
- **aarch64.** The bridge takes GStreamer from the machine by pkg-config. The target's build is the image's, with its
  own GStreamer, with the plugin's system part.
