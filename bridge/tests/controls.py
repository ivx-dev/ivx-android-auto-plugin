#!/usr/bin/env python3
"""The bridge's controls: one rule broken at a time, and the case that checks it must fail.

    python3 -I tests/controls.py            # from bridge/; every control, a build for each
    python3 -I tests/controls.py NAME       # one
    PART=2/3 python3 -I tests/controls.py   # the second of three parts, as GitHub runs them beside each other

Each control changes one file in place, runs its case (a unit case by --test_filter, or one of bridge_test.py's by
BRIDGE_CASE), and writes the file back as it was, whatever happened. A control whose text is not there once, which does
not build, or whose case still passes is reported, and the run ends with 1. GPL-3.0-or-later.
"""
import os
import pathlib
import shlex
import subprocess
import sys

TOP = pathlib.Path(__file__).resolve().parent.parent
# BAZEL: the command, with any startup options (as bridge/README.md says: the same --output_user_root as the tests, so that
# the modules fetched there are found; .bazelrc disables downloads). BAZEL_FLAGS: options of `bazel test`, e.g. --jobs=4.
BAZEL = shlex.split(os.environ.get("BAZEL", str(TOP.parent / "scripts/bazel")))
BAZEL_FLAGS = shlex.split(os.environ.get("BAZEL_FLAGS", ""))
S, H, M, K = "src/Session.cpp", "src/Session.hpp", "src/main.cpp", "src/Sockets.cpp"
UNIT, E2E = "//:session_test", "//:bridge_test"

# name: (file, the text, what it becomes, the test, the case[, options of its own])
CONTROLS = {
    "frames_group_not_given": (K, "::chown(path_.c_str(), static_cast<uid_t>(-1), found->gr_gid) != 0 || ", "",
                               E2E, "the_frame_socket_for_the_system_ui_alone", ["--spawn_strategy=local"]),   # the user's groups
    "frames_group_not_asked": (M, "    if (!frames.give(o.frames_group, error)) { say(error); return 2; }\n", "",
                               E2E, "the_frame_socket_for_the_system_ui_alone"),
    "view_user_not_asked": (M, '{ say("no user " + o.view_user); return 2; }', '{ say("no user " + o.view_user); }',
                            E2E, "the_frame_socket_for_the_system_ui_alone"),
    "a_view_of_any_user": (K, "&& c.uid == user_;", ";", E2E, "the_frame_socket_for_the_system_ui_alone"),
    "a_refused_view_takes_the_place": (K, "        ::close(fd);\n        ++refused_;\n        return false;", "        ++refused_;",
                                       E2E, "the_frame_socket_for_the_system_ui_alone"),
    "assistant_by_its_own_role": ("src/Media.cpp", 'case Role::Assistant: return "Call";', 'case Role::Assistant: return "Assistant";',
                                  E2E, "a_role_stream_by_its_lease"),
    "system_sounds_as_notifications": ("src/Media.cpp", 'case Role::System: return "System";', 'case Role::System: return "Notification";',
                                       E2E, "a_role_stream_by_its_lease"),
    "microphone_as_communication": ("src/Media.cpp", 'properties(in, "microphone", "Call", {});', 'properties(in, "microphone", "Communication", {});',
                                    E2E, "a_role_stream_by_its_lease"),
    "crop_not_in_the_header": (K, "const bool cut = crop_w_ &&", "const bool cut = false &&", E2E, "frames_cropped_to_the_margins_and_touch_inside"),
    "touch_beside_the_crop": (S, "static_cast<float>(in * (size - margin) / size)", "static_cast<float>(in)", E2E, "frames_cropped_to_the_margins_and_touch_inside"),
    "margins_not_declared": (S, 'R"(, "height_margin": )" +\n           std::to_string(s.height_margin)', 'R"(, "height_margin": )" +\n           std::to_string(0)',
                             UNIT, "Margins.declared_to_the_phone_when_they_fit"),
    "odd_margins_taken": (H, "width_margin % 2 == 0 && height_margin % 2 == 0 && ", "", UNIT, "Margins.declared_to_the_phone_when_they_fit"),
    "simple_face_gets_frames": (S, 'c->boolean("frames").value_or(false) && c->str("shown") == "full"', 'c->boolean("frames").value_or(false)',
                                UNIT, "Fixture.frames_for_the_full_face_alone"),
    "frames_kept_after_withdraw": (S, '        if (frames_) log("frames off");\n        frames_ = false;', '        if (frames_) log("frames off");',
                                   E2E, "no_frames_without_the_full_face"),
    "old_generation_adopted": (S, "if (generation_ == 0 && static_cast<uint32_t>(*g) > last_generation_)", "if (generation_ == 0)",
                               E2E, "an_old_generation_is_never_sent"),
    "touch_not_scaled": (S, "std::clamp(v / static_cast<double>(view), 0.0, 1.0)", "std::clamp(v, 0.0, 1.0)",
                         E2E, "touch_scaled_and_another_generation_dropped"),
    "touch_of_any_generation": (S, "!g || static_cast<uint32_t>(*g) != generation_ ||", "!g ||",
                                E2E, "touch_scaled_and_another_generation_dropped"),
    "stream_without_its_lease": (H, "phase_ == Phase::Session && generation_ != 0 && lease_[index(r)]; }", "phase_ == Phase::Session; }",
                                 E2E, "a_role_stream_by_its_lease"),
    "microphone_in_any_session": (H, "bool microphone_open() const { return role_open(Role::Call) || role_open(Role::Assistant); }",
                                  "bool microphone_open() const { return in_session(); }",
                                  E2E, "microphone_for_the_call_and_the_assistant"),
    "view_gone_ends_the_bridge": (M, 'say("view gone: the session goes on");', 'say("view gone"); running = false;',
                                  E2E, "the_view_closes_and_the_session_goes_on"),
    "heartbeat_not_watched": (M, "if (heartbeat && Clock::now() - *heartbeat", "if (false && Clock::now() - *heartbeat",
                              E2E, "the_engine_killed"),
    "credential_not_read": (S, 'const bool missing = c->str("state") == "missing";', "const bool missing = false;",
                            E2E, "no_credential_end_to_end"),
    "label_in_the_log": (S, 'log("a phone is there, by " + transport_);', 'log("a phone is there, by " + transport_ + ": " + label_);',
                         E2E, "nothing_of_the_phone_in_the_log"),
    "road_in_the_log": (S, '    log("status " + channel + " " + message);', '    log("status " + channel + " " + message + " " + text);',
                        UNIT, "Fixture.nothing_of_the_phone_in_the_log"),
    "focus_kept_from_the_manager": (S, '    if (!connected_ || !hello_ok_) { log("focus request with no manager: the engine\'s default"); return; }',
                                    "    return;", E2E, "focus_answered_through_the_manager"),
    "frame_size_misstated": (K, '.set("width", f.width)', '.set("width", f.stride)', E2E, "frames_decoded_at_their_size"),
    "next_road_not_read": (S, 'if (l.path == "steps.road.name" && road.empty()) road = l.value;', "(void)l;",
                           UNIT, "Fixture.status_to_the_manager"),
    "media_still_dropped": (S, "to_engine(ToEngine::Key, json::Writer().set(\"key\", *play ? \"play\" : \"pause\").dump());", "(void)play;",
                            E2E, "media_key_reaches_the_engine"),
    "status_not_offered": (S, 'R"({"id": 12, "navigation_status_service": {"minimum_interval_ms": 500, "type": "ENUM"}}, )" +', "",
                           UNIT, "Fixture.the_configuration_offers_the_status_and_two_keys"),
    "keys_not_declared": (S, '"keycodes_supported": [126, 127]', '"keycodes_supported": []',
                          UNIT, "Fixture.the_configuration_offers_the_status_and_two_keys"),
    "car_with_a_position": (S, 'R"("}, "night_mode": {"enabled": )"', 'R"("}, "location": {"latitude": 1}, "night_mode": {"enabled": )"',
                            UNIT, "Fixture.the_car_at_each_session_and_never_a_position"),
    # The connection's states (README.md): AA-S02 to S05, and the stop
    "declined_after_a_drop": (S, "                try_again();\n            }\n            return;\n        case Phase::Declined:\n            // The entry's",
                              "                phase(Phase::Declined);\n            }\n            return;\n        case Phase::Declined:\n            // The entry's",
                              E2E, "a_drop_is_taken_again"),
    "tries_never_end": (S, "    if (tries_ >= kRetryAfter.size()) { give_up(); return; }\n", "    if (tries_ >= kRetryAfter.size()) tries_ = 0;\n",
                        UNIT, "Fixture.tries_then_give_up_until_connect_or_a_replug"),
    "a_flapping_session_tried_for_ever": (S, "        if (now_ - session_since_ >= kSessionHeld) tries_ = 0;", "        tries_ = 0;",
                                          UNIT, "Fixture.a_session_that_drops_again_soon_is_a_failed_try"),
    "a_held_session_still_counted": (S, "        if (now_ - session_since_ >= kSessionHeld) tries_ = 0;", "        (void)session_since_;",
                                     UNIT, "Fixture.a_session_that_held_starts_the_tries_anew"),
    "the_reset_is_an_unplug": (S, "                if (now_ - declined_at_ >= kEndGrace) gone_away();\n                else absent_ = true;",
                               "                gone_away();", E2E, "the_persons_end_then_connect"),
    "an_unplug_in_the_grace_kept": (S, "            if (absent_ && now_ - declined_at_ >= kEndGrace) gone_away();", "            (void)absent_;",
                                    UNIT, "Fixture.an_unplug_after_the_end_leaves_declined"),
    "connect_not_heard": (S, "    if (name == \"connect\") {   // the person asks for Android Auto again, the phone still plugged in (no generation: no session)\n        person_connect();",
                          "    if (name == \"connect\") {\n        ++commands_dropped_;", E2E, "the_persons_end_then_connect"),
    "a_live_session_kept_declined": (S, "            if (status == \"connected\" && reset_seen_) {", "            if (false) {",
                                     UNIT, "Fixture.after_the_end_a_phone_the_engine_connected_is_a_session"),
    "no_fresh_session": (S, "            if (first && pick->str(\"status\") == \"connected\" && !credential_missing_) {",
                         "            if (false) {", E2E, "a_new_bridge_asks_a_fresh_session"),
    "end_before_the_session_dropped": (S, "        if (phase_ != Phase::Attached) { ++commands_dropped_;", "        if (true) { ++commands_dropped_;",
                                       UNIT, "Fixture.end_before_the_session"),
    "sigterm_not_caught": (M, "    std::signal(SIGTERM, stop_signal);\n", "", E2E, "sigterm_ends_it_quickly"),
    # the watchdog gone, and the orderly part stalled as a PipeWire wait stalled it on the bench: the stop is not cut
    "no_cut_for_a_stalled_stop": (M, "        std::_Exit(code);\n    }).detach();", "        (void)code;\n    }).detach();\n    std::this_thread::sleep_for(std::chrono::seconds(4));",
                                      E2E, "sigterm_ends_it_quickly"),
}


def run(name):
    file, old, new, target, case, *own = CONTROLS[name]
    path = TOP / file
    was = path.read_text()
    if was.count(old) != 1:
        print(f"{name}: its text is not in {file} once: the control does not apply")
        return False
    select = [f"--test_filter={case}"] if target == UNIT else [f"--test_env=BRIDGE_CASE={case}"]
    try:
        path.write_text(was.replace(old, new))
        r = subprocess.run(BAZEL + ["test"] + BAZEL_FLAGS + (own[0] if own else []) + [target, "--nocache_test_results"] + select,
                           cwd=TOP, capture_output=True, text=True)
    finally:
        path.write_text(was)
    out = r.stdout + r.stderr
    if "FAILED TO BUILD" in out or "Build did NOT complete successfully" in out:
        print(f"{name}: does not build: the control does not apply")
        why = [l for l in out.splitlines() if l.startswith("ERROR")][:2]
        for l in why:
            print("    " + l)
        return False
    if r.returncode == 0:
        print(f"{name}: {case} still passes: the control does not hold")
        return False
    print(f"{name}: {case} fails, as it must")
    return True


def main():
    part, parts = map(int, os.environ.get("PART", "1/1").split("/"))
    names = sys.argv[1:] or list(CONTROLS)[part - 1::parts]
    held = [run(n) for n in names]
    print("controls: all hold" if all(held) else "controls: %d do not hold" % held.count(False))
    return 0 if all(held) else 1


if __name__ == "__main__":
    sys.exit(main())
