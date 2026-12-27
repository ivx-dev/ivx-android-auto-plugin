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
        # session_test, textformat_test, bridge_test (about 50 s; it makes GStreamer's registry once, first)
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
  manager and never to the log.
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
- **The engine gone.** After 2 s without the engine's heartbeat (0010) the bridge tells the manager `ended(engine)` and ends
  with 3. Theia starts the engine and the bridge again; the manager's failure ends with the new bridge's `hello`.
- **No credential.** When the engine says it has no head unit credential (0009), the manager hears `ended(no_credential)`
  at once, and again for each phone that comes, which is not connected.

## Not here yet

- **Media keys.** The engine takes no key from its frontend, so the manager's `media` command is dropped with one log line.
  An engine patch for a key event is open.
- **The phone's status.** The engine's configuration from its frontend cannot declare the navigation, media and phone
  status services (ServiceConfig knows media sinks and sources, sensors, input and Bluetooth). A phone then sends no
  status, and `now_playing`, `next_turn` and `calling` stay empty. An engine patch to declare them is open; the bridge
  reads them already.
- **aarch64.** The bridge takes GStreamer from the machine by pkg-config. The target's build is the image's, with its
  own GStreamer, with the plugin's system part.
