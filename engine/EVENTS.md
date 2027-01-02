# The engine's messages to and from its frontend

The engine (OpenAutoCore at engine/PIN, with engine/patches) and its frontend, the plugin's system half, talk over
OpenAutoTransport v0.0.28: a Cap'n Proto `Envelope{version, msgType, timestampUsec, data}` in shared memory. The engine is
side A, the frontend side B. engine/patches/transport changes the transport in six ways:

- 0001 adds message types 11 to 14 and sets `protocolVersion` to 2. A side still at version 1 does not know these types.
- 0002 takes the shared memory's name from `IVX_AA_TRANSPORT_NAME` when it is set, else `openauto_core` as before.
- 0003 adds message type 15, key, and sets `protocolVersion` to 3.
- 0004 makes the shared memory its user's alone (0600).
- 0005 lets a side sleep until the other has written (a futex in the ring's header), where each looked every 1 ms. Both sides
  are to have it: a message of a side without it is taken up to 250 ms late.
- 0006 lets one thread of a side send at a time; of two messages sent at once one was lost or spoiled.

This page lists only what the IVX patches add or change. Upstream's own types keep their upstream meaning: VIDEO, the
audio streams, TOUCH, SENSOR, CONFIGURATION and CONTROL with its `device_list`. Every JSON body is UTF-8 JSON with no
trailing newline.

## Focus (engine patch 0002)

The engine no longer grants focus by itself. The frontend decides, because the car's audio policy lives in the frontend.

**focusRequest (12), engine to frontend.** Each focus request from the phone, as it came:

    {"id": 7, "kind": "audio", "request": "AUDIO_FOCUS_GAIN_TRANSIENT_MAY_DUCK"}
    {"id": 8, "kind": "nav",   "request": "NAV_FOCUS_PROJECTED"}

- `id` counts up from 1 for each engine process.
- For `kind: "audio"`, `request` is one of AUDIO_FOCUS_GAIN, AUDIO_FOCUS_GAIN_TRANSIENT, AUDIO_FOCUS_GAIN_TRANSIENT_MAY_DUCK
  or AUDIO_FOCUS_RELEASE.
- For `kind: "nav"`, `request` is NAV_FOCUS_NATIVE or NAV_FOCUS_PROJECTED.

**focusReply (13), frontend to engine.** The answer the phone is to get:

    {"id": 7, "state": "AUDIO_FOCUS_STATE_GAIN_TRANSIENT_GUIDANCE_ONLY"}
    {"id": 8, "focus": "NAV_FOCUS_PROJECTED"}

- `state` is any AudioFocusStateType name, for example AUDIO_FOCUS_STATE_GAIN or AUDIO_FOCUS_STATE_LOSS_TRANSIENT_CAN_DUCK.
- `focus` is NAV_FOCUS_PROJECTED or NAV_FOCUS_NATIVE. The phone draws its own navigation only after NAV_FOCUS_PROJECTED.
- **The defaults.** With no reply within **500 ms**, the engine answers AUDIO_FOCUS_STATE_LOSS (audio) or NAV_FOCUS_NATIVE
  (nav) itself. It does the same when a reply carries a value it cannot read. A reply that comes after the default, or with
  an unknown `id`, is dropped.

## Telephony audio (engine patch 0003)

**telephonyAudio (11), engine to frontend.** The call's sound, which upstream sent as systemAudio. Its format is the
phone's telephony stream, 16 kHz mono 16-bit PCM as Android Auto sends it. A first message with timestamp 0 is the
stream's configuration, as on the other audio types.

## Status (engine patch 0004)

**status (14), engine to frontend.** What the phone reports about navigation, media and calls, sent on so the frontend can
show it:

    {"channel": "navigation", "message": "NavigationState", "text": "<protobuf text format>"}

| channel | message |
|---|---|
| navigation | NavigationStatus, NavigationState, NavigationCurrentPosition, NavigationStatusStart, NavigationStatusStop |
| media | MediaPlaybackStatus, MediaPlaybackMetadata |
| phone | PhoneStatus, PhoneStatusInput |

- `text` is the parsed message in protobuf's text format, as `ShortDebugString` gives it, not JSON. The engine's build
  has no protobuf JSON converter, and text format can be read back with the same .proto files.
- These are the phone's contents: names, numbers, titles, places. **The engine never logs them** (AA-T05). Patch 0004 also
  takes them out of upstream's debug logs for notifications, the media browser and Bluetooth. The frontend must not log
  `text` either.

## The credential (engine patch 0009)

**credential, engine to frontend, on CONTROL.** After the configuration, and when the frontend sends
`{"action":"get_credential"}`:

    {"action":"credential","state":"missing"}

`present` when both files that IVX_AA_CERT_FILE and IVX_AA_KEY_FILE name can be opened (they are only opened, never read,
here), else `missing`. Without the credential a phone fails in the handshake, so the frontend takes none.

## The heartbeat (engine patch 0010)

**heartbeat (7), engine to frontend.** `{}` every 500 ms from the engine's main loop, once its configuration is there. A
killed engine sends no end and leaves its shared memory behind; the frontend knows it is gone when the heartbeat stops.

## The phone's status services (engine patch 0011)

Upstream's configuration could not declare them, so no phone sent its status. The frontend's configuration may now name, on
a channel each (ChannelId: 12, 13, 14):

    {"id": 12, "navigation_status_service": {"minimum_interval_ms": 500, "type": "ENUM"}}
    {"id": 13, "media_playback_service": {}}
    {"id": 14, "phone_status_service": {}}

`type` is `ENUM` or `IMAGE` (with `image_options` `width`, `height`, `colour_depth_bits`); IVX asks for `ENUM`, never a
picture. The phone's messages on them are the `status` events above. When the configuration arrives the engine logs what
it offers, by kind and channel only: `[AutoApp] Offers: media_sink@3 ... navigation_status@12 media_playback@13
phone_status@14`.

## Keys (engine patch 0012)

**key (15), frontend to engine.**

    {"key":"play"}

`play` or `pause` (IVX-PRJ-001 D3); the engine sends the phone an InputReport key event on the input channel, down then
up, with Android's key code 126 (media play) or 127 (media pause), and logs `KEY play` or `KEY pause`. Any other key is
refused with one log line. The configuration declares the two codes: `"keycodes_supported": [126, 127]` in
`input_source_service`. Without a session the key goes nowhere.

## Settings the patches read

| variable | patch | meaning |
|---|---|---|
| IVX_AA_CERT_FILE, IVX_AA_KEY_FILE | 0001 | the head unit's certificate and key, read from these files at run time; they are never in a file of this repository |
| IVX_AA_BT_HANDOFF | 0006 | unix socket (SOCK_SEQPACKET) on which the phone plugin hands over the RFCOMM connection: one message, the socket as SCM_RIGHTS and BlueZ's object path of the phone as text |
| IVX_AA_WIFI_FILE | 0006 | file with `ssid=` and `wpa_passphrase=` for wireless projection; without it, and without IVX_AA_BT_HANDOFF, wireless stays off |
| IVX_AA_DRIVER_POSITION | 0007 | LEFT, RIGHT or CENTER; without it, the configuration's value, else LEFT |
| IVX_AA_STATE_DIR | 0007 | folder for openauto.ini, openauto_wifi_recent.ini and openauto-logs.ini; without it, the working directory |
| IVX_AA_TRANSPORT_NAME | transport 0002 | the shared memory's name; without it, openauto_core |

## Fixed by the patches, not settings

- **No location.** The engine offers the phone no location sensor, and drops a location it is given with one log line
  (0005, IVX-PRJ-001 D2).
- **No adapter settings.** The engine sets no Bluetooth adapter property and registers no profile (0006). The phone
  plugin owns Bluetooth.
- **IVX's own name.** The phone is told it is talking to IVX's head unit, named IVX, with no car maker's name (0007).
