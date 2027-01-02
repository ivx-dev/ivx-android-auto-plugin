# Android Auto for IVX (plugin)

Android Auto shown and operated on the IVX unit, as a plugin of its own (the owner, 27 December 2026: "We're
releasing Android Auto and telephony as plugins"; "Android Auto carries GPL-3.0 - The plugin also will be GPL"). The
specification is [IVX-PRJ-001](https://github.com/ivx-dev/ivx-docs/blob/main/design/IVX-PRJ/IVX_Smartphone_Projection_v0.1.md);
the work is ivx subject s-027037fe.

This repository holds the source. A fleet builds the plugin itself and publishes it to its own depot, the store on its ground station
from which its cars take plugins: [theia-depot, `docs/depot.md`](https://github.com/perotheia/theia-depot/blob/main/docs/depot.md).

**Licence: GPL-3.0** (`LICENSE`), as the engine it carries. The manager and the view (`apps/`, `proto/`, `config/`, `qml/`,
`system/`, `tests/`) are our own code under Apache-2.0 within it (GPL-3.0 allows Apache-2.0 code in its work). They link
nothing of the engine's: the engine and the stand-in are Bazel modules of their own (`.bazelignore`), and the manager meets
the bridge on a socket, in JSON (`apps/AndroidAutoPlugin/BRIDGE.md`).

**No head unit's key is in this repository, in its packages or in any image** (IVX-PRJ-001 §0). Every open receiver compiles
in the same head-unit maker's certificate and key; `engine/strip-credential.py` cuts them out of the engine before any patch
of ours, the engine reads its credential from two files its unit names (`IVX_AA_CERT_FILE`, `IVX_AA_KEY_FILE`), and
`engine/check-no-credential.sh` fails on a PEM key or certificate in the sources or the binaries. Which credential a real phone
gets is the owner's decision D1; until then the plugin runs against the stand-in engine.

| Folder | What | Licence |
|---|---|---|
| `engine/` | OpenAutoCore at `engine/PIN` (50e89c4), the credential cut, our patches in `patches/` | GPL-3.0 |
| `bridge/` | `ivx-prj-bridge` (IVX-PRJ-001 §3, `bridge/README.md`): the transport's frontend side, GStreamer decode, frames to the view over the frame socket (`bridge/FRAMES.md`), sound to PipeWire per role | GPL-3.0 |
| `standin/` | a stand-in engine (`standin/README.md`): our own clips and scripted channels on the same transport, for the host and the guest | GPL-3.0 |
| `system/` | the model: `system/android_auto/package.art` (plugin 29, `system.android_auto`) and its compositions | Apache-2.0 |
| `apps/AndroidAutoPlugin/` | `ivx-prj-manager`, the model's Theia node (0xd0495301/29): the session's phases and generations, L8's grants, leases through the audio service, one guidance, one call, driving; the bridge's socket. `lib/` and `main/` are generated, `impl/` is ours | Apache-2.0 |
| `apps/AndroidAutoView/`, `qml/` | the view IVI Core loads (0xd0495302/29), on ivx-hmi's catalog alone: the card on Home and the simple face (455, 640) in words, never the picture; the full face (910, 1280) the phone's picture from edge to edge (the catalog's `Projection` on the frame socket), or what to do or what went wrong in words. Each face asks the manager for the screen at its room's size (Show) and gives it back when it goes (Withdraw), unless another face has come; End is Disconnect, a person's press | Apache-2.0 |
| `tests/` | the manager's tests: its rules alone (`session/`), and its process against a stub of the bridge playing `standin/scripts` (`service/`, `bridge/`), with their controls (`controls.py`) | Apache-2.0 |

## In the car

There is no button for it in the top bar. A phone that is plugged in and shows its screen brings the page up by itself, once; unplugged,
the page goes and what was there before is there again. Whoever leaves it finds it by its card on Home, which is there while the phone is, or asks
Nina. A call, the settings and typing come first, and it comes after them. This is ivx-hmi's (`ivi-core/README.md`, "A page that comes by itself";
its System UI of 29 December 2026 or later): the view says the connection's number (`visit`). An older System UI
opens the page from the card alone, which then stands on Home all the time.

Settings, Plugins, Car, Android Auto says how it is: no phone, no key, that the phone asks to be allowed, or that it refused; and has
Connect where the phone is plugged in and was not taken.

## The check on GitHub

Every push and pull request runs all tests of the manager and the view, the bridge and the stand-in engine, with their controls, against one commit of ivx-hmi; also
`plugin.yaml`, whether the generated files are as made, and that the engine's patches apply and leave no credential ([the check](.github/workflows/check.yml); each run's summary names
what did not run).

## The manager

From the repository's top, with the pinned Bazel (`scripts/bazel`, 9.1.0). `CACHE` is the Bazel output root to use (the
same one every time keeps what was fetched):

    CACHE=/path/to/your/bazel/output_root
    scripts/bazel --output_user_root="$CACHE" build --jobs=4 //...       # the manager, the view, android-auto.tar
    scripts/bazel --output_user_root="$CACHE" test --jobs=4 //tests/...  # session_test, manager_test, and android_auto_test
    scripts/bazel --output_user_root="$CACHE" test --jobs=4 //tests/service:manager_test --test_env=PRJ_CASE=faces_and_steps
    BAZEL="scripts/bazel --output_user_root=$CACHE" BAZEL_FLAGS=--jobs=4 python3 -I tests/controls.py
        # each control breaks one rule, its case must fail: "controls: all hold"
    scripts/bazel --output_user_root="$CACHE" shutdown

The bridge, the engine and the stand-in are Bazel modules of their own; their commands are in their READMEs
(`bridge/README.md`).

`manager_test` starts, for each case, a stub of the bridge (system python3 with PyYAML), a stand-in of the audio service
and the manager, and asks the manager over TIPC in a network namespace of its own (`block-network`), as the shell and
Nina would. The stand-in (`tests/audio/audio_standin.cc`) is ivx-hmi's own node port of the audio service
(`@ivx_hmi//audiod/node`, the address and messages of ivx-audiod) with a host that answers as the case tells it on
stdin: grant, grant ducked, deny, leave pending, refuse; and later duck, pause, restore or revoke a lease.
`android_auto_test` is the check of ivx-hmi's rig that every plugin has: IVI Core loads the view, and the manager is killed, hangs and comes back.
The view's faces are tested in ivx-hmi's view host, where IVI Core loads it, against the same stub and a stand-in of the frame
socket; its scripts there are `tests/bridge/scripts/view-*.yaml`.

| rule | case | IVX-PRJ-001 |
|---|---|---|
| the card and the simple face never get the phone's picture; a step of the pane keeps the session and its generation | faces_and_steps | AA-T01, PRJ-T01, PRJ-T02, §6.1 |
| the phone's audio focus is answered from the audio service's decision alone: granted is GAIN, refused is LOSS at once, pending past 450 ms leaves the engine's default; a ducked grant is a grant to the phone; a late decision is of nothing held | session_start, refused_is_loss, focus_not_answered, ducked_is_a_grant_to_the_phone, focus_wait_ends_before_the_engine | §6.4, AUD-T30, audiod/README.md |
| each lease is asked with its role: media Music, guidance Navigation (a prompt's, 15 s), the call and the phone's assistant Call, the session's own System | session_start, one_guidance, call_is_the_call_role, audio_asked_and_given_back | audiod/README.md |
| every lease is given back to the audio service at the end, at once, and at the engine's loss; when the audio service goes, what it granted is lost | end_during_a_call_hangs_nothing_up, killed_engine, killed_engine_gives_back_the_lease, audio_service_gone | PRJ-T03, AUD-T28 |
| the phone's call during a session takes the call role; media is ducked by the audio service's word, never by the manager; ending the session hangs nothing up | call_is_the_call_role, end_during_a_call_hangs_nothing_up | §6.6 |
| one guidance: navigation's focus is native while native navigation guides; the last started wins | one_guidance, native_guidance_takes_over | AA-T03, §6.6 |
| the engine restarted by Theia ends `failed(engine)`; the next session is the next generation | killed_engine, generations | §3 |
| no credential: `failed(no_credential)`, a phone not taken until it is gone or a new engine says hello (a car given its key starts the bridge again); a new engine ends every failure of the last | no_credential, a_new_engine_ends_a_failure | §5.4 |
| the car's driving and night, again to a bridge that comes later; never a position | car_readings, nothing_queued_without_a_bridge | §6.7, D2 |
| nothing of the phone's content in the manager's log | nothing_of_the_phone_in_the_log, log_has_no_label | AA-T05, §6.8 |
| what needs a session is refused without one; the bridge's messages before its hello, of another version or not JSON are not read | refused_without_a_session, another_version, not_a_message, hello_first, json_reads_flat_objects | |
| the person's End is `disconnected` while the phone stays, not idle; Connect starts it again without unplugging, the next generation; a new bridge forgets the End | ended_by_the_person, disconnect_then_connect, the_persons_end_then_connect, connect_after_the_bridge_gave_up, a_new_bridge_forgets_the_end, end_before_the_session | AA-S02, AA-S03 |
| a focus request before the session is held and answered from the audio service when the session comes, within its 450 ms; past them, the engine's default | focus_before_ready_is_held, focus_held_for_its_time | AA-S08 |
| the phone on its cable is one connection from its first session until it is unplugged, whatever ends and starts again on it, a restarted engine too: by it the shell brings the phone's screen up once and takes it away | connection_is_the_cable, connection_over_an_engine, unplugged_and_plugged_again, killed_engine | |
| the audio service restarted: its grants are lost at once, and asked again when it is back for what the phone still holds; the session goes on | audio_service_back, audio_back_asks_again | |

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
| 0009 | the credential's state to the frontend (CONTROL `credential`: present or missing, and on `get_credential`), so the manager shows NO_CREDENTIAL instead of a handshake failing | done: built; the real engine with no files says missing (bridge/tests/engine_check.sh) |
| 0010 | a heartbeat to the frontend every 500 ms, so a killed engine is seen | done: built; the bridge ends 2 s after the real engine is killed (engine_check.sh) |
| 0011 | the phone offered the navigation status (as enums, never a picture), media playback status and phone status services, so it sends them; the engine logs what it offers, by kind and channel | done: built; the real engine says it offers all three (engine_check.sh) |
| 0012 | media keys from the frontend: the transport's type 15, key (`patches/transport/0003`, protocolVersion 3), to the phone as play (126) or pause (127) key events; nothing else (D3) | done: built; the stand-in engine gets the manager's play and pause through the bridge (bridge_test) |
| 0013 | the transport's memory for its user alone, 0600 (`patches/transport/0004`): it was readable by every process | done: built; seen on the running engine |
| 0014 | only a phone is a phone: a device is judged by its interfaces, not taken for its class 0xEF (webcams, microphones), and one that the engine may not open is left out, unsaid | done: built; `engine/tests/run.sh`, with controls |
| 0015 | room for the phone's largest transfer: the USB read has 64 KiB, not 16384, so a full frame (16384 and its header) no longer overflows it and ends the session, as the phone's first media audio did on the bench | done: applies after 0014 (`engine/apply.sh`), compiles; not yet run on a phone |
| 0016 | a touch in the picture's own pixels: the bridge offers the phone a touchscreen of the picture's size (the video less its margins, 1280x400 for 1280x720 with 0x320) and sends 0..1 of that picture, so the engine takes no margin off (0.1.3 offered the whole video and the phone took a tap only sometimes; the bench, 27 December 2026) |
| 0017 | the transport's reader sleeps until something is written (`patches/transport/0005`), in the engine and the bridge: each woke about 920 times a second at rest to look | done: the bridge and the stand-in at rest 928 and 925 wakes a second before, 27 and 14 after; `bridge/tests` and the stand-in's loopback test; the engine for x86 921 before, 15 after |
| 0018 | one message at a time, whichever thread sends it (`patches/transport/0006`): of two sent at once one was lost or spoiled | done: the stand-in's loopback test, 192 runs: 16 lost one before, none after |

**The engine and the bridge ship together**, in one package of one build: both link the transport with the same patches. Since 0017 a
side waits to be told that something was written, and hears a side built without it up to 250 ms late.

## The wireless start: the phone plugin's part

The phone plugin (`ivx-phone-plugin`, M4) is the car's one Bluetooth owner. It registers Android Auto's RFCOMM profile
(UUID `4de17a00-52cb-11e6-bdf4-0800200c9a66`, channel 12) with BlueZ only while a paired phone is selected and this
plugin's hand-over socket listens, with `RequireAuthentication` true (the engine had false: the profile is only for a
bonded, selected phone). It hands the selected phone's connection over as patch 0006 takes it.

- The socket: `/run/ivx-plugins/android-auto/bt-handoff` (`IVX_AA_BT_HANDOFF`), in this plugin's unit's
  `RuntimeDirectory=ivx-plugins/android-auto`, mode 0660, group `ivx-android-auto`.
- The phone plugin's unit has `SupplementaryGroups=ivx-android-auto` and `aa_handoff` set to that path.
- The folder is this plugin's unit's, not plugin.yaml's `run` (which would be theia's): `Group=ivx-android-auto`,
  `RuntimeDirectory=ivx-plugins/android-auto`, `RuntimeDirectoryMode=0750`. The users `ivx-phone` and `ivx-android-auto`
  and their groups come with the base, so the phone starts in a car without this plugin.


    engine/prepare.sh /tmp/engine && cd /tmp/engine && bazel build -c opt //:openautocore    # Bazel 9.1.0, as every IVX repository
    engine/check-no-credential.sh /tmp/engine /tmp/engine/bazel-bin/openautocore

*Android Auto is a trademark of Google LLC. This plugin is not certified by Google.*
