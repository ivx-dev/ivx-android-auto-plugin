# The bridge and the view: the frame socket

The bridge (`ivx-prj-bridge`, this folder, GPL-3.0) gives the view (`apps/AndroidAutoView`, Apache-2.0) the phone's
picture, and takes its touches back. They meet on one socket. Nothing of the one is linked into the other. The
picture goes only to a view the manager has given the full face (IVX-PRJ-001 §3.1, AA-T01).

- **The socket.** A unix `SOCK_SEQPACKET` socket. The bridge listens on it, by default
  `/run/ivx-plugins/android-auto/frames.sock` (`--frames`), 0660 and of the group `ivx-projection` (`--frames-group`):
  the System UI's, not the whole plugin's, so the System UI does not also reach the Bluetooth hand-over beside it. A
  bridge that cannot give it that group does not start. The view connects. One view at a time: a new connection takes
  the old one's place, and only a connection of the System UI's user (`--view-user`, by default `agl-driver`; the
  peer's uid by SO_PEERCRED) is taken. Any other is closed at once, and the log says "a view refused" and nothing more.
  The boundary is the group, and the uid a second look: `agl-driver` is not the System UI's alone (other programs of
  the car run as that user), while `ivx-projection` is given only to the System UI's unit, by its drop-in
  (SupplementaryGroups=), and never to a user in the user table. Within that unit, which also runs the web cards' page
  processes with its user and group, their renderers are kept off the filesystem by Chromium's sandbox and cannot reach the socket; that holds only
  while the image leaves the sandbox on (no `QTWEBENGINE_DISABLE_SANDBOX`, no `--no-sandbox`).
- **A frame.** One packet per frame: a flat JSON object, with the frame's memory as one file descriptor in
  `SCM_RIGHTS`.

  | field | meaning |
  |---|---|
  | `frame` | counts up from 1 for each bridge process |
  | `generation` | the session's generation, as the manager counts it (BRIDGE.md) |
  | `width`, `height` | the decoded picture's size, in pixels |
  | `stride` | bytes from one row to the next, in the first plane |
  | `format` | GStreamer's name of the pixel format: `BGRx` on the host (`--convert`), the decoder's own on the target, for example `NV12` |
  | `memory` | `memfd`: a memfd of its own, sealed against writing, growing and shrinking; `dmabuf`: the decoder's dmabuf |
  | `offset`, `size` | where the picture starts in the memory, and how many bytes it has |
  | `crop_x`, `crop_y`, `crop_width`, `crop_height` | the part of the picture the view shows: the video less the margins the bridge declared to the phone (`--margins WxH`, half on each side; IVX-PRJ-001 §6.2), for example 0, 160, 1280, 400 of 1280×720 with margins 0×320. Without margins, all of it. Added after the first form: a view that does not read them shows the whole picture |

  The view maps the memory read-only and closes the descriptor when it has drawn the frame. A memfd is the view's alone.
  A dmabuf is the decoder's, lent for that frame.
- **What is sent.** Frames only while the manager's last `present` for the session's generation said `frames: true`
  with the full face, and until `withdraw`, `end` or the session's end. No frame of another generation is ever sent
  (CON-T08).
- **A slow view loses frames, never the session.** The bridge never waits for the view: a frame the socket cannot take
  at once is dropped and counted. A view that closes its socket ends nothing; the next view to connect gets the frames
  that follow.
- **A touch.** The view sends one packet per touch, a flat JSON object:

  | field | meaning |
  |---|---|
  | `generation` | the generation of the frames it is drawing |
  | `x`, `y` | where, in the view's own pixels (the size of the manager's last `present`), across the part it shows (`crop_*`): 0, 0 its top left |
  | `pointer` | which finger, from 0 |
  | `action` | `down`, `up`, `move`, `pointer_down` or `pointer_up` |

  The bridge scales it to the engine's 0..1 of the whole video, the margins added back, which the engine scales to the
  negotiated touch area. A touch of another
  generation, or while no picture is shown, goes nowhere and is counted.
