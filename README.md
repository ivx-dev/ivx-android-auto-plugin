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
| `adapter/` | (next) the plugin's process that reads the engine's shared memory and serves frames and events to the view over our own socket | GPL-3.0 |
| `standin/` | (next) a stand-in engine: our own recorded clip and scripted channels on the same transport, for the host and the guest | GPL-3.0 |
| `system/` | (next) the presenter, a Theia node: the session's states, leases and ducking through the audio service, one guidance, one call, driving | GPL-3.0 |
| `view/` | (next) the card, SIMPLE and FULL at 455, 910 and 1280, the picture as a texture, touch transformed | Apache-2.0 |

## The engine's patches (WP01's list, in order)

| # | Patch | State |
|---|---|---|
| 0001 | the credential from files | done: the patched engine has no PEM marker (upstream's has 2) |
| 0002 | audio and navigation focus asked of the audio service, not always granted; nav focus only without native guidance | |
| 0003 | telephony audio its own message type (upstream's own TODO) | |
| 0004 | navigation, media and phone status sent out as events | |
| 0005 | no location in the service discovery reply, none sent | |
| 0006 | one Bluetooth owner: no adapter properties set here, the profile through the phone plugin | |
| 0007 | IVX's own identity in service discovery; its files under the plugin's state folder | |
| 0008 | Bazel 9 (protobuf 33.4, rules_foreign_cc 0.15.1, the rest) | |

    engine/prepare.sh /tmp/engine && cd /tmp/engine && bazel build -c opt //:openautocore    # Bazel 8.5.1 until 0008
    engine/check-no-credential.sh /tmp/engine /tmp/engine/bazel-bin/openautocore

*Android Auto is a trademark of Google LLC. This plugin is not certified by Google.*
