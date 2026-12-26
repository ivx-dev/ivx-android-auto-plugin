# Android Auto for IVX (plugin)

Android Auto shown and operated on the IVX unit, as a plugin of the public marketplace (the owner, 27 December 2026: "We're
releasing Android Auto and telephony as plugins"; "Android Auto carries GPL-3.0 - The plugin also will be GPL"). The
specification is [IVX-PRJ-001](https://github.com/ivx-dev/ivx-docs/blob/main/design/IVX-PRJ/IVX_Smartphone_Projection_v0.1.md);
the work is ivx subject s-027037fe.

**Licence: GPL-3.0** (`LICENSE`), as the engine it carries. `view/` is our own code under Apache-2.0 within it (GPL-3.0 allows
Apache-2.0 code in its work): it is the part loaded into the System UI, and it links nothing of the engine's.

**No head unit's key is in this repository, in its packages or in any image** (IVX-PRJ-001 §0). Every open receiver compiles
in the same head-unit maker's certificate and key; `engine/strip-credential.py` cuts them out of the engine before any patch
of ours, the engine reads its credential from two files its unit names (`IVX_AA_CERT_FILE`, `IVX_AA_KEY_FILE`), and
`engine/check-no-credential.sh` fails on a PEM key or certificate in the sources or the binaries. Which credential a real phone
gets is the owner's decision D1; until then the plugin runs against the stand-in engine.

| Folder | What | Licence |
|---|---|---|
| `engine/` | OpenAutoCore at `engine/PIN` (50e89c4), the credential cut, our patches in `patches/` | GPL-3.0 |
| `bridge/` | (next) `ivx-prj-bridge` (IVX-PRJ-001 §3): the transport's frontend side, decode, frames to the view over the frame socket, sound to PipeWire per role | GPL-3.0 |
| `standin/` | a stand-in engine (`standin/README.md`): our own clips and scripted channels on the same transport, for the host and the guest | GPL-3.0 |
| `system/` | `ivx-prj-manager`, a Theia node: `system/android_auto/package.art` (plugin 29) is its model; the session's states, leases through the audio service, one guidance, one call, driving | Apache-2.0 |
| `view/` | (next) the card, SIMPLE and FULL at 455, 910 and 1280, the picture as a texture, touch transformed | Apache-2.0 |

## The engine's patches (WP01's list, in order)

| # | Patch | State |
|---|---|---|
| 0001 | the credential from files | done: the patched engine has no PEM marker (upstream's has 2) |
| 0002 | audio and navigation focus asked of the frontend (focusRequest/focusReply), not always granted; nav PROJECTED only on its word; 500 ms default LOSS / NATIVE | done: built; the stand-in's loopback test checks the default |
| 0003 | telephony audio its own message type, telephonyAudio (upstream's own TODO); the transport patched for types 11 to 14, protocolVersion 2 (`patches/transport/`) | done: built |
| 0004 | navigation, media and phone status sent out as `status` events (engine/EVENTS.md); their contents out of every log | done: built |
| 0005 | no location in the service discovery reply, none sent; a location given is dropped with one log line | done: built |
| 0006 | one Bluetooth owner: no adapter properties, no profile; the RFCOMM socket handed over on IVX_AA_BT_HANDOFF; Wi-Fi from IVX_AA_WIFI_FILE; wireless off unless configured | done: built; without configuration it opens no port |
| 0007 | IVX's own identity in service discovery; driver side from IVX_AA_DRIVER_POSITION (default LEFT); its files under IVX_AA_STATE_DIR | done: built |
| 0008 | Bazel 9.1.0 (protobuf 33.4, rules_cc 0.2.17, rules_foreign_cc 0.15.1, capnp-cpp 1.5.0, boost 1.89, googletest 1.17.0.bcr.2, hermetic_cc_toolchain 4.3.0, the rest) | done: amd64 and arm64 built on 9.1.0 |

    engine/prepare.sh /tmp/engine && cd /tmp/engine && bazel build -c opt //:openautocore    # Bazel 9.1.0, as every IVX repository
    engine/check-no-credential.sh /tmp/engine /tmp/engine/bazel-bin/openautocore

*Android Auto is a trademark of Google LLC. This plugin is not certified by Google.*
