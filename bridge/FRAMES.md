# The bridge and the view: the frame socket

The bridge (`ivx-prj-bridge`, this folder, GPL-3.0) gives the view (`apps/AndroidAutoView`, Apache-2.0) the phone's
picture, and takes its touches back. They meet on one socket. Nothing of the one is linked into the other. The
picture goes only to a view the manager has given the full face (IVX-PRJ-001 §3.1, AA-T01).

- **The socket.** A unix `SOCK_SEQPACKET` socket. The bridge listens on it, by default
  `/run/ivx-plugins/android-auto/frames.sock` (`--frames`), readable by the plugin's own user and group alone. The view
  connects. One view at a time: a new connection takes the old one's place.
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
  | `x`, `y` | where, in the view's own pixels (the size of the manager's last `present`) |
  | `pointer` | which finger, from 0 |
  | `action` | `down`, `up`, `move`, `pointer_down` or `pointer_up` |

  The bridge scales it to the engine's 0..1, which the engine scales to the negotiated touch area. A touch of another
  generation, or while no picture is shown, goes nowhere and is counted.
