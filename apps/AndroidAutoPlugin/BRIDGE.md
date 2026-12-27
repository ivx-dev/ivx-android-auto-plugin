# The bridge and the manager: the control socket

The manager (`ivx-prj-manager`, this folder, Apache-2.0) and the bridge (`ivx-prj-bridge`, `bridge/`, GPL-3.0) are two
processes of one plugin (IVX-PRJ-001 §3). They meet on one socket and in JSON only: nothing of the one is linked into
the other. Frames, sound and touch never cross here (§3.1).

- **The socket.** A unix `SOCK_SEQPACKET` socket. The bridge listens on it. Its path is the manager's parameter `bridge`,
  by default `/run/ivx-plugins/android-auto/bridge.sock` (config/android_auto.json). The manager connects. While the
  socket is not there, the manager tries again every 250 ms.
- **The messages.** One message is one packet: one flat JSON object in UTF-8, with names whose values are a text, a
  whole number or true/false, and nothing nested. A packet that is anything else is dropped with one log line, and the
  next one is read. A message is at most 64 KiB.
- **The version.** The bridge's first message is `hello` with `version: 1`. The manager reads nothing from a bridge
  before its hello, nor from a bridge that says another version. The manager's first command is its own `hello`.
- **The generation.** Each session the manager has counted carries a generation, one more at each `session`. The
  manager's commands about a session carry its `generation`. The bridge drops a command of another generation, as it
  drops input and frames of another one (CON-T08).
- **Privacy.** The phone's label, titles, artists and roads come in these messages. Neither side writes them into a log
  (§6.8, AA-T05). The manager logs phases, problems, sizes and counts.

## Bridge to manager

| event | fields | what the manager does |
|---|---|---|
| `hello` | `version` | reads what follows when it is 1. When the last bridge went away during a session, the manager has `failed(engine)`; this hello (Theia started the engine again) ends that failure |
| `attached` | `transport`: `usb` or `wifi` | idle to `attached`; in `attached` (after the person's Connect) it confirms it. In any other phase it is dropped. After a failure, the phone must first be gone (`detached`) |
| `negotiating` | | `attached` to `negotiating` |
| `session` | `phone` (its label, at most 47 bytes kept), `width`, `height` (the negotiated video size) | from `attached` or `negotiating` to `ready`; the generation is one more |
| `focus` | `id`, `kind` (`audio`, `nav`), `request` | the engine's focusRequest as it came (engine/EVENTS.md, 0002); answered with `focus_reply` below. One that comes in `attached` or `negotiating` is held and answered when the session comes, within 450 ms of its coming (below) |
| `now_playing` | `title`, `artist`, `playing` | kept for the simple face, in a session only |
| `next_turn` | `guiding`, `road`, `distance_m`, `turn` | likewise |
| `calling` | `on` | the phone reports a call, or no call. Nothing is ever hung up because of it |
| `ended` | `why`: `phone`, `person`, `no_credential`, `handshake`, `size`, `transport`, `engine` | `phone`: idle. `person`: `disconnected` (the phone is still there; Connect starts it again). The others: `failed` with that problem; `transport` is also the bridge giving up after its tries. An unknown `why` counts as `engine`. Every grant is given back |
| `detached` | | the phone is gone: idle, and a failure or the person's End is over |

The bridge reads the engine's `status` messages (protobuf text format, engine/EVENTS.md 0004) with the engine's .proto
files, and sends the manager only the fields above. The manager parses nothing of the phone's protocol.

## Manager to bridge

| command | fields | when |
|---|---|---|
| `hello` | `version` | first, at each connection |
| `car` | `driving`, `night` | at each connection and at each change. Unknown counts as driving. Never a position (D2) |
| `focus_reply` | `id`, and `state` (audio) or `focus` (nav) | the answer the phone is to get. **Audio:** the manager asks the audio service for the request's role (GAIN: media; GAIN_TRANSIENT: call while the phone reports a call, else the assistant; GAIN_TRANSIENT_MAY_DUCK: guidance) and answers from its lease. GRANTED and DUCKED both become GAIN (or GAIN_TRANSIENT for a transient request): the phone plays at full level and never ducks itself, because ducking is the audio service's alone (§6.4, AUD-T30). LOST becomes LOSS. RELEASE gives back every role and is answered LOSS. Without the audio service's answer within 450 ms, the manager sends nothing, and the engine's own default (LOSS at 500 ms) is the phone's answer. **Nav:** PROJECTED in a session while native navigation does not guide, else NATIVE (AA-T03) |
| `lease` | `generation`, `role`, `lease` (`granted`, `ducked`, `lost`) | at each answer of the audio service. The bridge plays that role's stream by it. With `lost`, the stream is silent at once (PRJ-T03) |
| `present` | `generation`, `shown` (`card`, `simple`, `full`), `frames`, `width`, `height` | L8's grant through the shell. `frames` is true for `full` only: the card and the simple face never get the phone's picture (AA-T01, PRJ-T01). A step of the pane is another `present` of the same generation, never an end (PRJ-T02) |
| `withdraw` | `generation` | L8 takes the screen back. The session goes on |
| `end` | `generation` | the person ends the session. The bridge ends it and answers `ended` with `why: person`. Nothing else is sent: a session ending never hangs up a call (§6.6). In `attached` or `negotiating` it has no `generation` (there is no session): the start under way is ended, likewise |
| `connect` | | the person's Connect, in `disconnected` or in `failed(transport)`: the phone taken again without unplugging. The manager is `attached` at once; the bridge answers `attached` (and the start), or `detached` when the phone is not listed |
| `media` | `generation`, `play` | Nina's play and pause (D3), and the card's key |

The tests' stub of the bridge (tests/bridge/stub_bridge.py) speaks this protocol. It plays standin/scripts as the
bridge would tell them.

## Added with the bridge (WP02)

What the bridge (`bridge/`) adds to the above. Nothing above changes, and the manager reads nothing new.

- **The generation, on the bridge's side.** The bridge does not count sessions: the first of the manager's commands about a
  session (`lease`, `present`, `withdraw`, `end` or `media`) with a generation higher than the last session's tells the
  bridge its number. When a manager connects again, the bridge starts from none: it plays no stream and shows no picture
  until the new manager says so, and replays `attached`, `negotiating` and `session` for a session that goes on.
- **`lease` may carry `token`**, the audio service's token for the role's stream. The bridge sets it as PipeWire's
  `ivx.aud.stream` on that stream (ivx-hmi audio/README.md, stream binding). The manager sends none: the bridge is a
  node part of the audio service, whose streams bind by unit and `media.role` (see below).
- **`ended` with `why: no_credential`** comes once when the engine says it has no head unit credential (engine patch 0009),
  and then after each `attached`: the phone is not connected.
- **`ended` with `why: engine`** comes when the engine's heartbeat stops (engine patch 0010). The bridge then ends with 3,
  and the manager sees its socket close.
- **`media`** reaches the engine as a key, `play` or `pause` (engine patch 0012); one without `play`, or of another
  session, is dropped.
- **The status messages** are read in protobuf's text format by the fields' paths, with the names of the engine's .proto
  files: MediaPlaybackMetadata `song`, `artist`; MediaPlaybackStatus `state`; NavigationStatus `status`; NavigationState
  `steps.road.name`, `steps.maneuver.type` of the first step; NavigationCurrentPosition `step_distance.distance.meters`;
  PhoneStatus `calls.phone_state`. `turn` is the NavigationManeuver type's number. `calling` is sent when it changes.

## Added with the audio service's node port (ivx-hmi 16a2ce8, audiod/README.md)

What the manager asks of the audio service, and how its answers reach the bridge. The bridge's messages do not change.

- **The manager is the plugin's one client of the audio service**, at its node port (`AudioPort`, 0xd0495303/0), with
  `audio` and `decisions` ports in the model (`system/android_auto/package.art`). The model's old `Lease` operation is
  gone: no other node can answer a lease.
- **The part is `android-auto`, of four roles** (`plugin.yaml`: `system.services`, `audio: {roles: [Music, Navigation,
  Call, System]}`, as the platform's `/etc/ivx/services.d/android-auto.yaml` names them). Each request names its role:
  media is `Music`, guidance `Navigation`, the call and the phone's assistant `Call` (`Assistant` is Nina's alone),
  the session's own sounds `System`, asked when the session begins and given back at its end.
- **The mode**: GAIN for media, the call and System, renewed every 10 s while held (the service's lease lives 30 s);
  GAIN_MAY_DUCK for a GAIN_TRANSIENT_MAY_DUCK request (guidance's prompt), 15 s, not renewed.
- **The engine is answered from the service's decision alone.** The service's answer to a request is pending, delayed or
  denied, never active: the grant comes as a decision. ACTIVE is `granted`, or `ducked` with LOSS_CAN_DUCK (both GAIN to
  the phone); SUSPENDED is `lost` and may be restored; REVOKED, RELEASED and DENIED are `lost` and end the lease; a
  refused request is LOSS at once. Nothing decided within 450 ms leaves the engine's default. A decision of an older
  revision than the last is not read.
- **Given back at once**: on the session's end, the engine's failure, the bridge's leaving and the phone's RELEASE (all
  but System's), and when the engine has answered by itself. When the audio service goes, what it granted is `lost`.
- **The manager never ducks or pauses by itself.** A call taken ducks media because the service says so (Call ducks
  Music to 0.15 and Navigation to 0.4); the bridge plays each stream by the `lease` the manager passes on.

## Added with the connection's states (27 December 2026, the owner's bench)

The bridge's phases and times are in `bridge/README.md`, "The connection's states". The manager's side:

- **`disconnected`** (`PROJECTION_DISCONNECTED`, the model's eighth phase): after the person's End (`ended(person)`), while
  the phone is still plugged in. The view says "Disconnected" with a **Connect** button (the model's `Connect`
  operation). `detached` makes it idle; a new bridge's `hello` too, for a new bridge does not know of the End.
- **Connect** (the model's operation, `ProjectionConnect`): refused unless `disconnected` or `failed(transport)` and a
  bridge is there; else the `connect` command and `attached` at once.
- **A session that ends by itself is taken again by the bridge**: the manager hears `ended(phone)` and then `attached`,
  `negotiating` and a new `session` (the next generation). When the bridge gives up after its tries it says
  `ended(transport)`: `failed(transport)`, which Connect or a replug ends.
- **A focus request before the session** (AA-S08: the phone asks media's focus as it connects, a media app resuming):
  held, not answered LOSS at once, and answered when the session comes, from the audio service's decision, within the
  450 ms it has from its coming. No session by then: nothing is sent, and the engine's default (LOSS at 500 ms) is the
  phone's answer. A request held while the start ends goes with it. Navigation's focus is held likewise.
- **The audio service restarted** (with PipeWire): what it granted is `lost` at once, as before. The phone was told GAIN
  and the engine takes no focus word of ours that is not an answer to its request, so the phone cannot be told LOSS to
  ask again: when the service is there again (the manager looks every second while the phone holds a role it had
  granted), each role the phone still holds, and System's for the session, is asked again (no engine waits: no focus
  reply), and its grant reopens the role's stream. The session goes on with its generation. A role the phone gave back
  meanwhile is not asked.
