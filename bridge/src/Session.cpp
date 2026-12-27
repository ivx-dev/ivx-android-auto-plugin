// Copyright 2026 the IVX authors. GPL-3.0-or-later (ivx-android-auto-plugin, LICENSE).
#include "Session.hpp"

#include <algorithm>
#include <cstdlib>
#include <map>
#include <utility>

#include "TextFormat.hpp"

namespace ivx::bridge {

const char* word(Role r) {
    switch (r) {
        case Role::Media: return "media";
        case Role::Guidance: return "guidance";
        case Role::System: return "system";
        case Role::Call: return "call";
        case Role::Assistant: return "assistant";
    }
    return "?";
}

std::optional<Role> role_of(std::string_view w) {
    for (const Role r : kRoles)
        if (w == word(r)) return r;
    return std::nullopt;
}

const char* Session::word(Phase p) {
    switch (p) {
        case Phase::Idle: return "idle";
        case Phase::Attached: return "attached";
        case Phase::Session: return "session";
        case Phase::Declined: return "declined";
        case Phase::Refused: return "refused";
    }
    return "?";
}

bool Settings::size_known(uint32_t w, uint32_t h) {
    return (w == 800 && h == 480) || (w == 1280 && h == 720) || (w == 1920 && h == 1080);
}

std::string configuration(const Settings& s) {
    const std::string pcm16 = R"("sampling_rate": 16000, "number_of_bits": 16, "number_of_channels": 1)";
    auto sink = [&](int id, const char* type, const std::string& format) {
        return "{\"id\": " + std::to_string(id) + R"(, "media_sink_service": {"available_type": "MEDIA_CODEC_AUDIO_PCM", "audio_type": ")" +
               type + R"(", "audio_configs": [{)" + format + R"(}], "available_while_in_call": true}})";
    };
    const std::string res = "VIDEO_" + std::to_string(s.width) + "x" + std::to_string(s.height);
    return std::string("{\"channels\": [") +
           R"({"id": 3, "media_sink_service": {"available_type": "MEDIA_CODEC_VIDEO_H264_BP", "video_configs": [{"codec_resolution": ")" + res +
           R"(", "frame_rate": "VIDEO_FPS_30", "width_margin": )" + std::to_string(s.width_margin) + R"(, "height_margin": )" +
           std::to_string(s.height_margin) + R"(, "density": )" + std::to_string(s.density) +
           R"(}], "available_while_in_call": true}}, )" +
           R"({"id": 9, "media_source_service": {"available_type": "MEDIA_CODEC_AUDIO_PCM", "audio_config": {)" + pcm16 + "}}}, " +
           R"({"id": 1, "sensor_source_service": {"sensors": [{"sensor_type": "SENSOR_DRIVING_STATUS_DATA"}, {"sensor_type": "SENSOR_NIGHT_MODE"}]}}, )" +
           R"({"id": 8, "input_source_service": {"touchscreen": [{"width": )" + std::to_string(s.touch_width()) + R"(, "height": )" +
           std::to_string(s.touch_height()) + R"(}], "keycodes_supported": [126, 127]}}, )" +   // media play and pause (0012, D3)
           R"({"id": 10, "bluetooth_service": {"car_address": "", "supported_pairing_methods": ["BLUETOOTH_PAIRING_UNAVAILABLE"]}}, )" +
           sink(4, "AUDIO_STREAM_MEDIA", R"("sampling_rate": 48000, "number_of_bits": 16, "number_of_channels": 2)") + ", " +
           sink(6, "AUDIO_STREAM_SYSTEM_AUDIO", pcm16) + ", " + sink(5, "AUDIO_STREAM_GUIDANCE", pcm16) + ", " +
           sink(7, "AUDIO_STREAM_TELEPHONY", pcm16) + ", " +
           // the phone's status (engine patch 0011): navigation as enums, never a picture; media playback; the phone
           R"({"id": 12, "navigation_status_service": {"minimum_interval_ms": 500, "type": "ENUM"}}, )" +
           R"({"id": 13, "media_playback_service": {}}, )" +
           R"({"id": 14, "phone_status_service": {}}], )" +
           R"("can_play_native_media_during_vr": false, "display_name": "IVX", "probe_for_support": false, )" +
           R"("connection_configuration": {"ping_configuration": {"timeout_ms": 3000, "interval_ms": 1000, "high_latency_threshold_ms": 200, "tracked_ping_count": 5}}, )" +
           R"("headunit_info": {"make": "IVX", "model": "IVX", "year": "2026", "vehicle_id": "ivx", "head_unit_make": "IVX", "head_unit_model": "IVX", )" +
           R"("head_unit_software_build": "1", "head_unit_software_version": "1.0"}})";
}

// ---- outboxes ------------------------------------------------------------------------------------------------------

void Session::to_manager(const json::Writer& w) {
    if (connected_) manager_.push_back(w.dump());
}

std::vector<std::string> Session::take_to_manager() { return std::exchange(manager_, {}); }
std::vector<EngineMessage> Session::take_to_engine() { return std::exchange(engine_, {}); }
std::vector<std::string> Session::take_log() { return std::exchange(log_, {}); }

void Session::phase(Phase p) {
    if (p != phase_) log(std::string("phase ") + word(phase_) + " -> " + word(p));
    phase_ = p;
}

void Session::clear_session() {
    last_generation_ = std::max(last_generation_, generation_);
    generation_ = 0;
    frames_ = false;
    lease_.fill(false);
    tokens_.clear();
    media_ = {};
    nav_ = {};
    calling_ = false;
}

// ---- the manager ---------------------------------------------------------------------------------------------------

void Session::manager_connected() {
    connected_ = true;
    hello_ok_ = false;
    // A manager counts its sessions from its own start: what it held went with the last one
    last_generation_ = 0;
    generation_ = 0;
    frames_ = false;
    lease_.fill(false);
    to_manager(json::Writer().set("event", "hello").set("version", kVersion));
    log("manager connected");
    const auto attached = [&] { to_manager(json::Writer().set("event", "attached").set("transport", transport_)); };
    if (credential_missing_) {
        if (phase_ == Phase::Refused) attached();
        to_manager(json::Writer().set("event", "ended").set("why", "no_credential"));
    } else if (phase_ == Phase::Declined) {   // the person's End stands: the phone is there, not taken
        attached();
        to_manager(json::Writer().set("event", "ended").set("why", "person"));
    } else if (phase_ == Phase::Refused) {    // given up after the tries
        attached();
        to_manager(json::Writer().set("event", "ended").set("why", "transport"));
    } else if (phase_ == Phase::Attached) {
        attached();
        to_manager(json::Writer().set("event", "negotiating"));
    } else if (phase_ == Phase::Session) {
        attached();
        to_manager(json::Writer().set("event", "negotiating"));
        announce_session();
    }
}

void Session::manager_gone() {
    if (!connected_) return;
    connected_ = false;
    hello_ok_ = false;
    // Its grants went with it: no stream plays, no picture is sent, until a manager says so again
    frames_ = false;
    lease_.fill(false);
    log("manager gone");
}

bool Session::adopt(const json::Value& c) {
    const auto g = c.whole_number("generation");
    if (!g || *g <= 0 || phase_ != Phase::Session) return false;
    if (generation_ == 0 && static_cast<uint32_t>(*g) > last_generation_) {
        // The manager counts the sessions; the first command about this one tells its number (BRIDGE.md, the generation)
        generation_ = static_cast<uint32_t>(*g);
        log("generation " + std::to_string(generation_));
    }
    return static_cast<uint32_t>(*g) == generation_;
}

void Session::send_car() {
    if (!driving_) return;
    // The engine's names (SensorHandler): a driving car keeps the phone from taking typed input; never a position (D2)
    to_engine(ToEngine::Sensor, std::string(R"({"driving_status": {"status": ")") + (*driving_ ? "no_keyboard_input" : "unrestricted") +
                                     R"("}, "night_mode": {"enabled": )" + (night_.value_or(false) ? "true" : "false") + "}}");
}

void Session::manager_packet(std::string_view packet) {
    const auto c = json::parse(packet);
    if (!c || c->kind != json::Value::Object) { ++commands_dropped_; log("manager packet that is not an object: dropped"); return; }
    const std::string name = c->str("command");
    if (name == "hello") {
        hello_ok_ = c->whole_number("version") == kVersion;
        log(hello_ok_ ? "manager hello" : "manager speaks another version: its commands are not read");
        return;
    }
    if (!hello_ok_) { ++commands_dropped_; log("manager command before its hello: dropped"); return; }
    if (name == "car") {
        driving_ = c->boolean("driving").value_or(true);   // unknown counts as driving
        night_ = c->boolean("night").value_or(false);
        send_car();
        return;
    }
    if (name == "focus_reply") {
        const auto id = c->whole_number("id");
        if (!id) { ++commands_dropped_; log("focus reply without its id: dropped"); return; }
        json::Writer w;
        w.set("id", *id);
        if (const std::string s = c->str("state"); !s.empty()) w.set("state", s);
        else if (const std::string f = c->str("focus"); !f.empty()) w.set("focus", f);
        else { ++commands_dropped_; log("focus reply without its answer: dropped"); return; }
        to_engine(ToEngine::FocusReply, w.dump());
        return;
    }
    if (name == "connect") {   // the person asks for Android Auto again, the phone still plugged in (no generation: no session)
        person_connect();
        return;
    }
    if (name == "end" && !c->get("generation")) {
        // The person's End before a session (the manager at attached or negotiating): the start under way is ended
        if (phase_ != Phase::Attached) { ++commands_dropped_; log("end of no session while " + std::string(word(phase_)) + ": dropped"); return; }
        to_engine(ToEngine::Control, json::Writer().set("action", "disconnect_device").set("id", device_).dump());
        to_manager(json::Writer().set("event", "ended").set("why", "person"));
        try_at_.reset(), try_until_.reset(), fresh_until_.reset();
        declined_at_ = now_;
        absent_ = false;
        reset_seen_ = false;
        phase(Phase::Declined);
        return;
    }
    if (name != "lease" && name != "present" && name != "withdraw" && name != "end" && name != "media") {
        ++commands_dropped_;
        log("manager command of no known kind: dropped");
        return;
    }
    if (!adopt(*c)) {   // of another session, or of none (CON-T08)
        ++commands_dropped_;
        log(name + " of another generation: dropped");
        return;
    }
    if (name == "lease") {
        const auto r = role_of(c->str("role"));
        const std::string l = c->str("lease");
        if (!r || (l != "granted" && l != "ducked" && l != "lost")) { ++commands_dropped_; log("lease of no known role or kind: dropped"); return; }
        const bool open = l != "lost";   // ducked plays: the audio service ducks it, never the bridge (§6.4)
        if (lease_[index(*r)] != open) log(std::string(ivx::bridge::word(*r)) + (open ? " stream opens" : " stream closes"));
        lease_[index(*r)] = open;
        // The audio service's token for the stream, when the manager has one (BRIDGE.md, added): PipeWire's ivx.aud.stream
        if (const std::string t = c->str("token"); !t.empty()) tokens_[*r] = t;
        else if (!open) tokens_.erase(*r);
    } else if (name == "present") {
        // The picture goes to the view with the full face alone (AA-T01): the manager says so with frames
        const bool frames = c->boolean("frames").value_or(false) && c->str("shown") == "full";
        const auto w = c->whole_number("width"), h = c->whole_number("height");
        if (w && h && *w > 0 && *h > 0) { view_w_ = static_cast<uint32_t>(*w); view_h_ = static_cast<uint32_t>(*h); }
        if (frames != frames_) log(frames ? "frames on at " + std::to_string(view_w_) + "x" + std::to_string(view_h_) : std::string("frames off"));
        frames_ = frames;
    } else if (name == "withdraw") {
        if (frames_) log("frames off");
        frames_ = false;
    } else if (name == "end") {
        to_engine(ToEngine::Control, json::Writer().set("action", "disconnect_device").set("id", device_).dump());
        to_manager(json::Writer().set("event", "ended").set("why", "person"));
        clear_session();
        // Not taken again until the person asks (connect) or the phone is unplugged; the engine's own reset of the phone,
        // which takes its entry away and back, is neither (kEndGrace)
        declined_at_ = now_;
        absent_ = false;
        reset_seen_ = false;
        phase(Phase::Declined);
    } else {   // media: play or pause alone (D3), to the engine as a key (engine patch 0012); adopt() above keeps it to this session
        const auto play = c->boolean("play");
        if (!play) { ++commands_dropped_; log("media without play: dropped"); return; }
        to_engine(ToEngine::Key, json::Writer().set("key", *play ? "play" : "pause").dump());
        log(*play ? "media key play" : "media key pause");
    }
}

// ---- the engine ----------------------------------------------------------------------------------------------------

void Session::engine_configuration_requested() {
    to_engine(ToEngine::Configuration, configuration(settings_));
    // and whether it can make a session at all (engine patch 0009)
    to_engine(ToEngine::Control, R"({"action":"get_credential"})");
    log("configuration sent: " + std::to_string(settings_.width) + "x" + std::to_string(settings_.height));
}

void Session::announce_session() {
    to_manager(json::Writer().set("event", "session").set("phone", label_).set("width", settings_.width).set("height", settings_.height));
}

void Session::devices(const json::Value& list) {
    if (list.kind != json::Value::Array) return;
    const json::Value* mine = nullptr;
    const json::Value* pick = nullptr;
    for (const auto& d : list.items) {
        if (d.kind != json::Value::Object) continue;
        if (!device_.empty() && d.str("id") == device_) mine = &d;
        if (!pick || (d.str("status") == "connected" && pick->str("status") != "connected")) pick = &d;
    }
    const bool first = !heard_list_;
    heard_list_ = true;
    listed_ = mine != nullptr;
    const std::string status = mine ? mine->str("status") : "";
    switch (phase_) {
        case Phase::Idle:
            if (!pick) return;
            if (first && pick->str("status") == "connected" && !credential_missing_) {
                // A session from before this bridge (it was started again mid-session, S05): it missed the video's codec
                // configuration, and a picture needs a new start. The engine is asked for a fresh session: disconnect_device
                // (it resets the phone's USB), then connect_device when the phone is listed again.
                device_ = pick->str("id");
                transport_ = pick->str("transport") == "usb" ? "usb" : "wifi";
                label_ = pick->str("displayName");
                log("a session from before this bridge: a fresh one asked");
                to_manager(json::Writer().set("event", "attached").set("transport", transport_));
                to_manager(json::Writer().set("event", "negotiating"));
                to_engine(ToEngine::Control, json::Writer().set("action", "disconnect_device").set("id", device_).dump());
                tries_ = 0;
                fresh_until_ = now_ + kFreshWait;
                phase(Phase::Attached);
                return;
            }
            tries_ = 0;   // a phone come: its own tries
            take(*pick);
            return;
        case Phase::Attached:
            if (fresh_until_) {   // waiting for the phone after the engine's reset; its old `connected` is not this session
                if (mine && status != "connected") {
                    fresh_until_.reset();
                    connect_now();
                }
                return;
            }
            if (!mine) {
                gone_away();
            } else if (status == "connected") {
                to_session(*mine);
            } else if (status == "connecting") {
                connecting_ = true;
            } else if (connecting_ && !try_at_) {
                log("the try did not give a session");   // the engine went from connecting back to available
                try_again();
            }
            return;
        case Phase::Session:
            if (!mine || status != "connected") {
                // Ended by itself (the phone, a USB error, the pings): never Declined, which is the person's alone
                to_manager(json::Writer().set("event", "ended").set("why", "phone"));
                clear_session();
                if (!mine) { gone_away(); return; }
                if (now_ - session_since_ >= kSessionHeld) tries_ = 0;
                log("the session ended by itself, the phone still there");
                if (tries_ < kRetryAfter.size()) {
                    to_manager(json::Writer().set("event", "attached").set("transport", transport_));
                    to_manager(json::Writer().set("event", "negotiating"));
                }
                try_again();
            }
            return;
        case Phase::Declined:
            // The entry's leaving within kEndGrace of the End is the engine's reset of the phone; its coming back is not
            // a new phone. An absence at the grace's end, or after it, is the unplug (tick).
            if (!mine) {
                reset_seen_ = true;
                if (now_ - declined_at_ >= kEndGrace) gone_away();
                else absent_ = true;
                return;
            }
            absent_ = false;
            // A phone the engine connected by itself after it went away (as upstream's frontend shows any device listed
            // connected, its Disconnect notwithstanding): a session, not a black pane over a live one. A `connected` from
            // before the engine took the phone off its list is the old session's, and stays declined.
            if (status == "connected" && reset_seen_) {
                log("the engine connected the phone by itself: a session");
                gone_away();
                take(*mine);
            }
            return;
        case Phase::Refused:
            if (!mine) gone_away();
            return;
    }
}

void Session::take(const json::Value& d) {
    device_ = d.str("id");
    transport_ = d.str("transport") == "usb" ? "usb" : "wifi";
    label_ = d.str("displayName");
    log("a phone is there, by " + transport_);
    to_manager(json::Writer().set("event", "attached").set("transport", transport_));
    if (credential_missing_) {
        // No head unit credential: no session can be made (engine patch 0009); the phone is not taken
        to_manager(json::Writer().set("event", "ended").set("why", "no_credential"));
        why_ = Why::NoCredential;
        phase(Phase::Refused);
        return;
    }
    to_manager(json::Writer().set("event", "negotiating"));
    if (d.str("status") == "connected") {
        to_session(d);
    } else {
        connect_now();
    }
}

void Session::connect_now() {
    to_engine(ToEngine::Control, json::Writer().set("action", "connect_device").set("id", device_).dump());
    try_at_.reset();
    try_until_ = now_ + kAttemptWait;
    connecting_ = false;
    phase(Phase::Attached);
}

void Session::try_again() {
    if (tries_ >= kRetryAfter.size()) { give_up(); return; }
    const auto after = kRetryAfter[tries_++];
    try_at_ = now_ + after;
    try_until_.reset();
    connecting_ = false;
    log("the phone is taken again in " + std::to_string(after.count()) + " ms (try " + std::to_string(tries_) + " of " +
        std::to_string(kRetryAfter.size()) + ")");
    phase(Phase::Attached);
}

void Session::give_up() {
    log("the phone was not taken again after " + std::to_string(kRetryAfter.size()) + " tries: not until it is plugged in again or Connect");
    to_manager(json::Writer().set("event", "ended").set("why", "transport"));
    try_at_.reset(), try_until_.reset();
    why_ = Why::Tries;
    phase(Phase::Refused);
}

void Session::gone_away() {
    to_manager(json::Writer().set("event", "detached"));
    try_at_.reset(), try_until_.reset(), fresh_until_.reset();
    absent_ = false;
    tries_ = 0;
    why_ = Why::None;
    phase(Phase::Idle);
}

void Session::to_session(const json::Value& d) {
    if (const std::string l = d.str("displayName"); !l.empty()) label_ = l;
    try_at_.reset(), try_until_.reset();
    session_since_ = now_;
    announce_session();
    phase(Phase::Session);
    send_car();
}

void Session::person_connect() {
    // After the person's End, or after the bridge gave up (Refused for its tries): leave it, and take the phone if it is
    // listed. A phone not listed now (the engine's reset under way) is said gone; it is taken when it comes back.
    if (phase_ != Phase::Declined && !(phase_ == Phase::Refused && why_ == Why::Tries)) {
        if (phase_ == Phase::Idle) to_manager(json::Writer().set("event", "detached"));   // no phone: the manager hears so
        else log(std::string("connect while ") + word(phase_) + ": nothing to do");
        return;
    }
    log("connect asked");
    tries_ = 0;
    why_ = Why::None;
    if (!listed_) { gone_away(); return; }
    to_manager(json::Writer().set("event", "attached").set("transport", transport_));
    to_manager(json::Writer().set("event", "negotiating"));
    connect_now();
}

void Session::tick(Clock::time_point now) {
    now_ = now;
    switch (phase_) {
        case Phase::Attached:
            if (fresh_until_ && now_ >= *fresh_until_) {
                log("the phone did not come back after the engine's reset");
                gone_away();
            } else if (try_at_ && now_ >= *try_at_) {
                log("try " + std::to_string(tries_) + ": connect_device");
                connect_now();
            } else if (try_until_ && now_ >= *try_until_ && !fresh_until_) {
                log("the try gave no session in time");
                try_until_.reset();
                try_again();
            }
            return;
        case Phase::Declined:
            if (absent_ && now_ - declined_at_ >= kEndGrace) gone_away();   // unplugged: it stayed away past the grace
            return;
        default:
            return;
    }
}

void Session::engine_control(std::string_view body) {
    const auto c = json::parse(body);
    if (!c || c->kind != json::Value::Object) { log("engine control that is not an object: dropped"); return; }
    const std::string action = c->str("action");
    if (action == "device_list") {
        if (const json::Value* d = c->get("devices")) devices(*d);
        if (phase_ == Phase::Idle) device_.clear(), label_.clear();
    } else if (action == "credential") {
        const bool missing = c->str("state") == "missing";
        if (missing && !credential_missing_) {
            log("the engine has no head unit credential: no session can be made");
            to_manager(json::Writer().set("event", "ended").set("why", "no_credential"));
            if (phase_ == Phase::Attached) {
                try_at_.reset(), try_until_.reset(), fresh_until_.reset();
                why_ = Why::NoCredential;
                phase(Phase::Refused);
            }
        }
        credential_missing_ = missing;
    }
}

void Session::engine_focus_request(std::string_view body) {
    const auto f = json::parse(body);
    if (!f || f->kind != json::Value::Object || !f->whole_number("id")) { log("focus request that cannot be read: the engine's default"); return; }
    // The manager decides (BRIDGE.md focus); without a manager the engine's own 500 ms default is the answer
    if (!connected_ || !hello_ok_) { log("focus request with no manager: the engine's default"); return; }
    to_manager(json::Writer().set("event", "focus").set("id", *f->whole_number("id")).set("kind", f->str("kind")).set("request", f->str("request")));
}

void Session::engine_status(std::string_view body) {
    const auto s = json::parse(body);
    if (!s || s->kind != json::Value::Object) return;
    if (phase_ != Phase::Session) return;   // a status of no session
    const std::string channel = s->str("channel"), message = s->str("message"), text = s->str("text");
    log("status " + channel + " " + message);   // its contents never (AA-T05)
    if (channel == "media") status_media(message, text);
    else if (channel == "navigation") status_navigation(message, text);
    else if (channel == "phone") status_phone(message, text);
}

void Session::status_media(const std::string& message, const std::string& text) {
    const auto t = text::read(text);
    if (!t) { log("status that is not text format: dropped"); return; }
    if (message == "MediaPlaybackMetadata") {
        media_.title = text::first(*t, "song").value_or("");
        media_.artist = text::first(*t, "artist").value_or("");
    } else if (message == "MediaPlaybackStatus") {
        if (const auto st = text::first(*t, "state")) media_.playing = *st == "PLAYING" || *st == "2";
    } else {
        return;
    }
    to_manager(json::Writer().set("event", "now_playing").set("title", media_.title).set("artist", media_.artist).set("playing", media_.playing));
}

namespace {

// NavigationManeuver.NavigationType, by the names text format writes
int64_t turn_number(const std::string& v) {
    static const char* const names[] = {
        "UNKNOWN", "DEPART", "NAME_CHANGE", "KEEP_LEFT", "KEEP_RIGHT", "TURN_SLIGHT_LEFT", "TURN_SLIGHT_RIGHT", "TURN_NORMAL_LEFT",
        "TURN_NORMAL_RIGHT", "TURN_SHARP_LEFT", "TURN_SHARP_RIGHT", "U_TURN_LEFT", "U_TURN_RIGHT", "ON_RAMP_SLIGHT_LEFT",
        "ON_RAMP_SLIGHT_RIGHT", "ON_RAMP_NORMAL_LEFT", "ON_RAMP_NORMAL_RIGHT", "ON_RAMP_SHARP_LEFT", "ON_RAMP_SHARP_RIGHT",
        "ON_RAMP_U_TURN_LEFT", "ON_RAMP_U_TURN_RIGHT", "OFF_RAMP_SLIGHT_LEFT", "OFF_RAMP_SLIGHT_RIGHT", "OFF_RAMP_NORMAL_LEFT",
        "OFF_RAMP_NORMAL_RIGHT", "FORK_LEFT", "FORK_RIGHT", "MERGE_LEFT", "MERGE_RIGHT", "MERGE_SIDE_UNSPECIFIED",
        "ROUNDABOUT_ENTER", "ROUNDABOUT_EXIT", "ROUNDABOUT_ENTER_AND_EXIT_CW", "ROUNDABOUT_ENTER_AND_EXIT_CW_WITH_ANGLE",
        "ROUNDABOUT_ENTER_AND_EXIT_CCW", "ROUNDABOUT_ENTER_AND_EXIT_CCW_WITH_ANGLE", "STRAIGHT", "FERRY_BOAT", "FERRY_TRAIN",
        "DESTINATION", "DESTINATION_STRAIGHT", "DESTINATION_LEFT", "DESTINATION_RIGHT"};
    for (size_t i = 0; i < sizeof names / sizeof *names; ++i)
        if (v == names[i]) return static_cast<int64_t>(i);
    char* end = nullptr;
    const long n = std::strtol(v.c_str(), &end, 10);
    return end && *end == 0 && !v.empty() ? n : 0;
}

}  // namespace

void Session::status_navigation(const std::string& message, const std::string& text) {
    const auto t = text::read(text);
    if (!t) { log("status that is not text format: dropped"); return; }
    if (message == "NavigationStatus") {
        const std::string st = text::first(*t, "status").value_or("");
        nav_.guiding = st == "ACTIVE" || st == "REROUTING" || st == "1" || st == "3";
        if (!nav_.guiding) nav_ = {};
    } else if (message == "NavigationStatusStop") {
        nav_ = {};
    } else if (message == "NavigationState") {
        // the next step is the first one
        std::string road;
        int64_t turn = 0;
        for (const auto& l : *t) {
            if (l.occurrence != 0) continue;
            if (l.path == "steps.road.name" && road.empty()) road = l.value;
            if (l.path == "steps.maneuver.type" && !turn) turn = turn_number(l.value);
        }
        nav_.road = road;
        nav_.turn = turn;
    } else if (message == "NavigationCurrentPosition") {
        if (const auto m = text::first(*t, "step_distance.distance.meters")) nav_.distance_m = std::strtoll(m->c_str(), nullptr, 10);
    } else {
        return;
    }
    to_manager(json::Writer().set("event", "next_turn").set("guiding", nav_.guiding).set("road", nav_.road)
                   .set("distance_m", nav_.distance_m).set("turn", nav_.turn));
}

void Session::status_phone(const std::string& message, const std::string& text) {
    if (message != "PhoneStatus") return;
    const auto t = text::read(text);
    if (!t) { log("status that is not text format: dropped"); return; }
    bool on = false;
    for (const auto& l : *t)
        if (l.path == "calls.phone_state" && l.value != "INACTIVE" && l.value != "UNKNOWN" && l.value != "3" && l.value != "0") on = true;
    if (on == calling_) return;
    calling_ = on;
    to_manager(json::Writer().set("event", "calling").set("on", on));
}

void Session::engine_lost() {
    if (lost_) return;
    lost_ = true;
    log("the engine is gone (no heartbeat)");
    if (phase_ == Phase::Session || phase_ == Phase::Attached) to_manager(json::Writer().set("event", "ended").set("why", "engine"));
    clear_session();
    phase(Phase::Idle);
}

// ---- the view ------------------------------------------------------------------------------------------------------

std::optional<Settings::TouchArea> Settings::touch_area(const std::string& word) {
    if (word == "ui") return TouchArea::Ui;
    if (word == "video") return TouchArea::Video;
    if (word == "picture") return TouchArea::Picture;
    return std::nullopt;
}

std::optional<Touch> Session::view_touch(std::string_view packet) {
    const auto t = json::parse(packet);
    if (!t || t->kind != json::Value::Object) { ++touches_dropped_; return std::nullopt; }
    const auto g = t->whole_number("generation");
    const auto x = t->get("x"), y = t->get("y");
    static const std::map<std::string, uint32_t> actions = {{"down", 0}, {"up", 1}, {"move", 2}, {"pointer_down", 5}, {"pointer_up", 6}};
    const auto a = actions.find(t->str("action"));
    // A touch of another session, or with no picture shown, goes nowhere (CON-T08)
    if (!frames_on() || !g || static_cast<uint32_t>(*g) != generation_ || !x || !y || x->kind != json::Value::Number ||
        y->kind != json::Value::Number || a == actions.end() || view_w_ == 0 || view_h_ == 0) {
        ++touches_dropped_;
        return std::nullopt;
    }
    // From the view's size, which spans the picture it shows (the video less its margins, FRAMES.md crop), to 0..1 of
    // the touchscreen offered (Settings::touch); the engine scales it to that touchscreen's pixels
    const auto area = settings_.touch;
    const auto norm = [area](double v, uint32_t view, uint32_t size, uint32_t margin) {
        const double in = std::clamp(v / static_cast<double>(view), 0.0, 1.0);   // 0..1 of the picture
        switch (area) {
            case Settings::TouchArea::Ui: return static_cast<float>(in * (size - margin) / size);
            case Settings::TouchArea::Video: return static_cast<float>((in * (size - margin) + margin / 2.0) / size);
            case Settings::TouchArea::Picture: break;
        }
        return static_cast<float>(in);
    };
    Touch out;
    out.x = norm(x->number, view_w_, settings_.width, settings_.width_margin);
    out.y = norm(y->number, view_h_, settings_.height, settings_.height_margin);
    out.pointer = static_cast<uint32_t>(t->whole_number("pointer").value_or(0));
    out.action = a->second;
    return out;
}

}  // namespace ivx::bridge
