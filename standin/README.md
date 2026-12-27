# The stand-in engine

A program of our own, GPL-3.0-or-later, that takes the engine's place for the frontend: it is OpenAutoTransport side A
and sends what the patched OpenAutoCore sends (../engine/EVENTS.md). It needs no phone, no Android Auto certificate or
key, and no network. It is for building and testing the plugin's system half and view on a desk or in CI.

    bazel run //:standin -- $PWD/scripts/call.yaml          # from standin/; Bazel 9.1.0
    IVX_AA_TRANSPORT_NAME=mytest bazel-bin/standin scripts/guidance.yaml
    bazel-bin/standin --check scripts/*.yaml                # read a script without playing it

It prints one JSON line for each thing it sends or receives: `focus_request`, `focus_reply`, `focus_default`,
`status`, `audio_start`, `video_start`, `device_list` and others.

## What it plays

- **Video.** clips/clip-800x480.h264 and clips/clip-1280x720.h264. We made both from ffmpeg's own test pattern with
  clips/make-clips.sh: 30 s each, H.264 baseline in Annex B, under 2 MB, so both are committed. The codec configuration
  goes first with timestamp 0, then one access unit per frame at 30 frames a second, as the engine sends them.
- **Audio.** Tones in 20 ms chunks. Media is 48 kHz stereo; guidance, system and telephony are 16 kHz mono. Each goes
  on its own message type; telephony goes on telephonyAudio.
- **Focus.** Each request goes out as a focusRequest. The stand-in waits 500 ms for the frontend's focusReply and, as
  the engine does, takes LOSS (audio) or NATIVE (nav) when no reply comes.
- **Status.** status messages with the engine's channel and message names. `text` is whatever the script says, in
  protobuf text form.
- **Heartbeat.** A heartbeat every 500 ms, as engine patch 0010 sends it. A killed stand-in stops it, and the bridge
  knows the engine is gone.
- **The credential.** As engine patch 0009, a CONTROL `credential` message at start and on `get_credential`: `missing`
  when IVX_AA_CERT_FILE or IVX_AA_KEY_FILE is given and names no readable file, else `present`. The stand-in needs no
  credential, so with neither given it says `present`; the engine says `missing` then.
- **The device list.** The stand-in phone is absent, listed (`available`) or `connected`, as in the engine's list.
  `session_start` connects it (with `early: true` before the frontend has asked for the list, as a phone connected
  before a bridge started again; else after the frontend's first `get_devices`, at most 1 s), `listed` lists it not
  connected, `drop` ends its session by itself with the phone still listed, `session_end` takes it away. `get_devices`
  is answered. As the engine does, `connect_device` connects a listed phone (a new session: its video starts again
  with the codec configuration), and `disconnect_device` takes it off the list and lists it again, not connected, 1 s
  later (the engine's USB reset).

## Scripts

One step per line, as a YAML flow mapping:

    - {at: 0.5, do: focus, kind: audio, request: AUDIO_FOCUS_GAIN}

The steps are wait_config, session_start, listed, drop, session_end, video, audio, focus, status, crash and end. The reader refuses
any step, focus request or status message the engine could not send, and names the line it is on.

| script | what it plays |
|---|---|
| session-start.yaml | the configuration asked for, the phone connects, nav and audio focus, video, media, a playback status |
| call.yaml | media, then an incoming call: transient focus, the call on telephonyAudio, focus released and media back |
| guidance.yaml | navigation status, a ducking focus request, the prompt on guidanceAudio, focus released |
| session-end.yaml | 1280x720 video, focus released, nav back to NATIVE, the phone gone from the device list |
| killed-engine.yaml | the engine is killed in the middle of projection (SIGKILL, exit 137): no end, the shared memory left behind |

## Tests

    bazel test //:all                  # script_test, h264_test, tone_test, scripts_test (fast)
    bazel test //:loopback_test        # manual: the stand-in against a side B over its own shared memory

Each test has a control: a case that must fail if the thing under test were wrong.

- The script reader must refuse bad steps.
- The splitter must find no frames in bytes with no start code.
- The tone count must change with the frequency.
- scripts_test must refuse a broken script.
- loopback_test leaves one focus request unanswered and expects the 500 ms default for it only.

third_party/transport_patches links to ../engine/patches/transport, so the stand-in and the engine speak the same
patched transport.
