#!/usr/bin/env python3
"""The manager's controls: one place of the rules broken at a time, and the case that checks it must fail.

    python3 -I tests/controls.py            # from the repository's top; every control, a build for each
    python3 -I tests/controls.py NAME       # one
    PART=2/3 python3 -I tests/controls.py   # the second of three parts, as GitHub runs them beside each other

Each control changes one file in place, runs its case, and writes the file back as it was, whatever happened. A
control whose change does not apply (the text is not there any more), or whose case still passes, is reported, and
the run ends with 1. Apache-2.0.
"""
import os
import pathlib
import shlex
import subprocess
import sys

TOP = pathlib.Path(__file__).resolve().parent.parent
# BAZEL: the command with any startup options (e.g. "scripts/bazel --output_user_root=DIR"); BAZEL_FLAGS: options of
# `bazel test` (e.g. --jobs=4). README.md, "The manager".
BAZEL = shlex.split(os.environ.get("BAZEL", str(TOP / "scripts/bazel")))
BAZEL_FLAGS = shlex.split(os.environ.get("BAZEL_FLAGS", ""))
SESSION = "apps/AndroidAutoPlugin/impl/Session.cc"
HANDLERS = "apps/AndroidAutoPlugin/impl/AndroidAutoPlugin_handlers.cc"

# name: (file, the text, what it becomes, the test, the case)
CONTROLS = {
    "simple_face_gets_frames": (SESSION, '.set("frames", shown == FULL)', '.set("frames", shown != CARD)',
                                "//tests/service:manager_test", "faces_and_steps"),
    "a_step_is_a_new_session": (SESSION, "    state_.shown = shown;\n    phase(PRESENTING);",
                                "    state_.shown = shown;\n    ++state_.generation;\n    phase(PRESENTING);",
                                "//tests/service:manager_test", "faces_and_steps"),
    "grants_kept_at_engine_loss": (SESSION, "    else if (linked()) phase(FAILED, ENGINE);     // the engine went with it; its grants are revoked (§3, AUD-T28)\n    else return;\n    clear();",
                                   "    else if (linked()) phase(FAILED, ENGINE);     // the engine went with it; its grants are revoked (§3, AUD-T28)\n    else return;",
                                   "//tests/service:manager_test", "killed_engine_gives_back_the_lease"),
    "engine_failure_never_ends": (SESSION, "        else if (state_.phase == FAILED) phase(IDLE);",
                                  "        else if (false) phase(IDLE);",
                                  "//tests/service:manager_test", "killed_engine"),
    "a_missing_key_outlives_its_engine": (SESSION, "        else if (state_.phase == FAILED) phase(IDLE);",
                                          "        else if (state_.phase == FAILED && state_.problem == ENGINE) phase(IDLE);",
                                          "//tests/session:session_test", "a_new_engine_ends_a_failure"),
    "phone_guides_beside_native": (SESSION, 'request == "NAV_FOCUS_PROJECTED" && !native_;', 'request == "NAV_FOCUS_PROJECTED";',
                                   "//tests/service:manager_test", "one_guidance"),
    "call_as_the_assistant": (SESSION, "return state_.calling ? CALL : ASSISTANT;", "return ASSISTANT;",
                              "//tests/service:manager_test", "call_is_the_call_role"),
    "end_hangs_up": (SESSION, '    if (in_session()) send(json::Object().set("command", "end").set("generation", state_.generation));',
                     '    if (in_session()) send(json::Object().set("command", "end").set("generation", state_.generation));\n'
                     '    if (state_.calling) send(json::Object().set("command", "hang_up"));',
                     "//tests/service:manager_test", "end_during_a_call_hangs_nothing_up"),
    "late_answer_taken": (SESSION, "        return Said::Refused;   // nothing asked nor held",
                          "        (void)0;   // nothing asked nor held",
                          "//tests/session:session_test", "focus_wait_ends_before_the_engine"),
    # The audio service's node port (audiod/README.md): the engine is answered from its decisions alone
    "engine_answered_before_the_service_decides": (HANDLERS, "        s.held[name] = Held{r.reply.lease, a.role, !prompt};",
                                                   "        s.held[name] = Held{r.reply.lease, a.role, !prompt};\n        s.session->lease(a.role, kGranted);",
                                                   "//tests/service:manager_test", "focus_not_answered"),
    "refusal_left_to_the_engine": (HANDLERS, "            s.session->lease(a.role, kLost);\n            continue;",
                                   "            continue;", "//tests/service:manager_test", "refused_is_loss"),
    "role_not_named": (HANDLERS, "        put(m.role, name);", '        put(m.role, "Music");',
                       "//tests/service:manager_test", "session_start"),
    "prompt_asked_as_music": (HANDLERS, "        m.mode = prompt ? FOCUS(Mode, GAIN_MAY_DUCK) : FOCUS(Mode, GAIN);",
                              "        m.mode = FOCUS(Mode, GAIN);", "//tests/service:manager_test", "one_guidance"),
    "leases_kept_at_the_end": (SESSION, "    give_back(true);   // every lease is given back now", "    // every lease is given back now",
                               "//tests/service:manager_test", "end_during_a_call_hangs_nothing_up"),
    "release_never_sent": (HANDLERS, "                m.lease = h->second.lease;\n                rt::call<FocusAnswer>(s.audio->ref, m, 0, kAnswer);",
                           "                m.lease = h->second.lease;", "//tests/service:manager_test", "killed_engine_gives_back_the_lease"),
    "phone_release_takes_system": (SESSION, "        give_back(false);", "        give_back(true);",
                                   "//tests/session:session_test", "audio_asked_and_given_back"),
    "manager_ducks_for_a_call": (SESSION, "    set_lease(role, lease);\n    // The bridge plays each role's stream by its lease",
                                 "    set_lease(role, lease);\n    if (role == CALL && lease == GRANTED && lease_of(MEDIA) == GRANTED) { set_lease(MEDIA, DUCKED); send(json::Object().set(\"command\", \"lease\").set(\"generation\", state_.generation).set(\"role\", \"media\").set(\"lease\", \"ducked\")); }\n    // The bridge plays each role's stream by its lease",
                                 "//tests/service:manager_test", "call_is_the_call_role"),
    "grants_outlive_the_service": (SESSION, "        else if (lease_of(r) == GRANTED || lease_of(r) == DUCKED) lease(r, LOST);\n", "",
                                   "//tests/service:manager_test", "audio_service_gone"),
    "revoked_lease_kept": (HANDLERS, "        case FOCUS(State, DENIED): l = kLost; s.held.erase(h); break;",
                           "        case FOCUS(State, DENIED): l = kLost; break;", "//tests/service:manager_test", "ducked_is_a_grant_to_the_phone"),
    "a_pause_is_the_end": (HANDLERS, "        case FOCUS(State, SUSPENDED): l = kLost; break;   // silent for a while; it may be restored",
                           "        case FOCUS(State, SUSPENDED): l = kLost; s.held.erase(h); break;", "//tests/service:manager_test", "ducked_is_a_grant_to_the_phone"),
    "ducked_ducks_the_phone": (SESSION, 'const char* state = lease == LOST ? "AUDIO_FOCUS_STATE_LOSS"',
                               'const char* state = lease == LOST ? "AUDIO_FOCUS_STATE_LOSS" : lease == DUCKED ? "AUDIO_FOCUS_STATE_LOSS_TRANSIENT_CAN_DUCK"',
                               "//tests/service:manager_test", "ducked_is_a_grant_to_the_phone"),
    "label_in_the_log": (SESSION, '        say("session " + std::to_string(state_.generation)',
                         '        say(std::string("phone ") + state_.phone);\n        say("session " + std::to_string(state_.generation)',
                         "//tests/service:manager_test", "nothing_of_the_phone_in_the_log"),
    "any_version": (SESSION, '        hello_ok_ = e.number("version") == kVersion;', "        hello_ok_ = true;",
                    "//tests/service:manager_test", "another_version"),
    "no_credential_takes_a_phone": (SESSION, "        if (state_.phase != IDLE && state_.phase != ATTACHED) { say(std::string(\"attached in \")",
                                    "        if (state_.phase != IDLE && state_.phase != ATTACHED && state_.phase != FAILED) { say(std::string(\"attached in \")",
                                    "//tests/service:manager_test", "no_credential"),
    "car_not_sent_again": (SESSION, '    send(json::Object().set("command", "car").set("driving", bool(state_.driving)).set("night", night_));\n    say("bridge connected");',
                           '    say("bridge connected");', "//tests/service:manager_test", "car_readings"),
    "wait_as_long_as_the_engine": ("apps/AndroidAutoPlugin/impl/Session.hh", "kFocusWait{450}", "kFocusWait{500}",
                                   "//tests/session:session_test", "focus_wait_ends_before_the_engine"),
    # The connection's state machine (AA-S02, S08, the audio service's restart)
    "the_persons_end_is_idle": (SESSION, '        if (why == "person") phase(DISCONNECTED);', '        if (why == "person") phase(IDLE);',
                                "//tests/service:manager_test", "disconnect_then_connect"),
    "connect_never_taken": (SESSION, "(!after_end && !given_up)) return Said::Refused;", "true) return Said::Refused;",
                            "//tests/service:manager_test", "disconnect_then_connect"),
    "connect_after_any_failure": (SESSION, "state_.phase == FAILED && state_.problem == TRANSPORT;", "state_.phase == FAILED;",
                                  "//tests/session:session_test", "connect_after_the_bridge_gave_up"),
    "a_new_bridge_keeps_the_end": (SESSION, "        else if (state_.phase == DISCONNECTED) phase(IDLE);\n", "",
                                   "//tests/session:session_test", "a_new_bridge_forgets_the_end"),
    "end_names_an_old_generation": (SESSION, '    else send(json::Object().set("command", "end"));',
                                    '    else send(json::Object().set("command", "end").set("generation", state_.generation));',
                                    "//tests/session:session_test", "end_before_the_session"),
    "focus_before_ready_is_loss": (SESSION, "    if ((state_.phase == ATTACHED || state_.phase == NEGOTIATING) && (kind == \"audio\" || kind == \"nav\")) {",
                                   "    if (false) {", "//tests/service:manager_test", "focus_before_ready_is_held"),
    "held_past_its_time": (SESSION, "            if (h.until > now) answer(h.id, h.kind, h.request, h.until);",
                           "            if (true) answer(h.id, h.kind, h.request, h.until);", "//tests/session:session_test", "focus_held_for_its_time"),
    "audio_not_asked_again": (HANDLERS, "        s.session->audio_back();\n", "", "//tests/service:manager_test", "audio_service_back"),
    "given_back_asked_again": (SESSION, "            again_.erase(r);\n", "", "//tests/session:session_test", "audio_back_asks_again"),
    # The phone on its cable, whose screen the shell brings up once (0.2.2)
    "each_session_a_connection": (SESSION, "        if (state_.connection == 0) state_.connection = ++connections_;",
                                  "        state_.connection = ++connections_;", "//tests/session:session_test", "connection_is_the_cable"),
    "unplugged_is_not_over": (SESSION, "        leave();\n        phase(IDLE);", "        phase(IDLE);",
                              "//tests/service:manager_test", "unplugged_and_plugged_again"),
    "a_lost_engine_keeps_the_phone": (SESSION, "    if (back_by_ && *back_by_ <= now) leave();\n", "",
                                      "//tests/session:session_test", "connection_over_an_engine"),
    "a_lost_engine_is_unplugged": (SESSION, "    if (state_.connection != 0) back_by_ = now + kEngineBack;", "    leave();",
                                   "//tests/service:manager_test", "killed_engine"),
    "nested_json_read": ("apps/AndroidAutoPlugin/impl/Json.cc", "        if (s.compare(at, 4, \"true\") == 0)",
                         "        if (s[at] == '{' || s[at] == '[') { while (at < s.size() && s[at] != '}' && s[at] != ']') ++at; ++at; return v; }\n        if (s.compare(at, 4, \"true\") == 0)",
                         "//tests/session:session_test", "json_reads_flat_objects"),
}


def run(name):
    file, old, new, target, case = CONTROLS[name]
    path = TOP / file
    was = path.read_text()
    if was.count(old) != 1:
        print(f"{name}: its text is not in {file} once: the control does not apply")
        return False
    try:
        path.write_text(was.replace(old, new))
        r = subprocess.run(BAZEL + ["test"] + BAZEL_FLAGS + [target, f"--test_env=PRJ_CASE={case}", "--nocache_test_results"],
                           cwd=TOP, capture_output=True, text=True)
    finally:
        path.write_text(was)
    out = r.stdout + r.stderr
    built = "Build did NOT complete successfully" not in out and "FAILED TO BUILD" not in out
    if r.returncode == 0:
        print(f"{name}: {case} still passes: the control does not hold")
        return False
    if not built:
        print(f"{name}: the broken build does not build: the control proves nothing")
        print(r.stderr[-2000:])
        return False
    print(f"{name}: {case} fails, as it must")
    return True


def main():
    part, parts = map(int, os.environ.get("PART", "1/1").split("/"))
    names = sys.argv[1:] or list(CONTROLS)[part - 1::parts]
    bad = [n for n in names if n not in CONTROLS]
    if bad:
        sys.exit(f"no such control: {', '.join(bad)}")
    held = [run(n) for n in names]
    print("controls: all hold" if all(held) else f"controls: {held.count(False)} of {len(held)} do not hold")
    sys.exit(0 if all(held) else 1)


if __name__ == "__main__":
    main()
