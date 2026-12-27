// Copyright 2026 the IVX authors. GPL-3.0-or-later (ivx-android-auto-plugin, LICENSE).
// The bridge's rules alone (src/Session.cpp). The phone, its songs and roads here are made up.
#include <gtest/gtest.h>

#include <map>
#include <string>
#include <vector>

#include "Json.hpp"
#include "Session.hpp"

using namespace ivx::bridge;

namespace {

const char* const kLabel = "Made-up phone 3";
const char* const kId = "made-up-device-0042";
const char* const kSong = "Made-up song of the test";
const char* const kArtist = "Made-up singer";
const char* const kRoad = "Made-up road";

std::string device_list(const char* status) {
    if (!status) return R"({"action":"device_list","devices":[]})";
    return std::string(R"({"action":"device_list","devices":[{"id":")") + kId + R"(","displayName":")" + kLabel +
           R"(","transport":"wireless","status":")" + status + R"("}]})";
}

json::Value object(const std::string& s) {
    auto v = json::parse(s);
    EXPECT_TRUE(v && v->kind == json::Value::Object) << s;
    return v ? *v : json::Value{};
}

std::vector<std::string> events(Session& s) {
    std::vector<std::string> out;
    for (const auto& m : s.take_to_manager()) out.push_back(object(m).str("event"));
    return out;
}

struct Fixture : ::testing::Test {
    Session s{Settings{}};
    std::vector<std::string> logs;

    void SetUp() override {
        s.manager_connected();
        s.manager_packet(R"({"command":"hello","version":1})");
        s.take_to_manager();
    }
    void keep_logs() { for (auto& l : s.take_log()) logs.push_back(l); }
    void start_session() {
        s.engine_control(device_list("connected"));
        keep_logs();
        s.take_to_manager();
    }
    void lease(int generation, const char* role, const char* l) {
        s.manager_packet(std::string(R"({"command":"lease","generation":)") + std::to_string(generation) + R"(,"role":")" + role +
                         R"(","lease":")" + l + R"("})");
    }
    void present(int generation, const char* shown, bool frames, int w = 1000, int h = 500) {
        s.manager_packet(std::string(R"({"command":"present","generation":)") + std::to_string(generation) + R"(,"shown":")" + shown +
                         R"(","frames":)" + (frames ? "true" : "false") + R"(,"width":)" + std::to_string(w) + R"(,"height":)" +
                         std::to_string(h) + "}");
    }
};

}  // namespace

TEST_F(Fixture, session_from_the_device_list) {
    s.engine_control(device_list("connected"));
    const auto m = s.take_to_manager();
    ASSERT_EQ(m.size(), 3u);
    EXPECT_EQ(object(m[0]).str("event"), "attached");
    EXPECT_EQ(object(m[0]).str("transport"), "wifi");
    EXPECT_EQ(object(m[1]).str("event"), "negotiating");
    const auto session = object(m[2]);
    EXPECT_EQ(session.str("event"), "session");
    EXPECT_EQ(session.str("phone"), kLabel);
    EXPECT_EQ(session.whole_number("width"), 800);
    EXPECT_EQ(session.whole_number("height"), 480);
    EXPECT_TRUE(s.in_session());
}

TEST_F(Fixture, an_available_phone_is_connected) {
    s.engine_control(R"({"action":"device_list","devices":[{"id":"u1","displayName":"x","transport":"usb","status":"available"}]})");
    EXPECT_EQ(events(s), (std::vector<std::string>{"attached", "negotiating"}));
    const auto e = s.take_to_engine();
    ASSERT_EQ(e.size(), 1u);
    EXPECT_EQ(object(e[0].body).str("action"), "connect_device");
    s.engine_control(R"({"action":"device_list","devices":[{"id":"u1","displayName":"x","transport":"usb","status":"connected"}]})");
    EXPECT_EQ(events(s), (std::vector<std::string>{"session"}));
}

TEST_F(Fixture, generation_adopted_and_an_old_one_dropped) {
    start_session();
    lease(5, "media", "granted");
    EXPECT_EQ(s.generation(), 5u);
    EXPECT_TRUE(s.role_open(Role::Media));
    s.engine_control(device_list(nullptr));   // the phone is gone
    EXPECT_EQ(events(s), (std::vector<std::string>{"ended", "detached"}));
    EXPECT_FALSE(s.role_open(Role::Media));
    start_session();
    lease(5, "media", "granted");             // the last session's: dropped (CON-T08)
    EXPECT_EQ(s.generation(), 0u);
    EXPECT_FALSE(s.role_open(Role::Media));
    lease(6, "media", "granted");
    EXPECT_EQ(s.generation(), 6u);
    EXPECT_TRUE(s.role_open(Role::Media));
    lease(7, "media", "lost");                // not this one's
    EXPECT_TRUE(s.role_open(Role::Media));
}

TEST_F(Fixture, frames_for_the_full_face_alone) {
    start_session();
    present(1, "simple", true);   // a simple face never gets the picture, whatever it says (AA-T01)
    EXPECT_FALSE(s.frames_on());
    present(1, "card", true);
    EXPECT_FALSE(s.frames_on());
    present(1, "full", true);
    EXPECT_TRUE(s.frames_on());
    present(1, "full", false);
    EXPECT_FALSE(s.frames_on());
    present(1, "full", true);
    s.manager_packet(R"({"command":"withdraw","generation":1})");
    EXPECT_FALSE(s.frames_on());
    EXPECT_TRUE(s.in_session());   // the session goes on
}

TEST_F(Fixture, touch_scaled_and_another_generation_dropped) {
    start_session();
    present(2, "full", true, 1000, 500);
    auto t = s.view_touch(R"({"generation":2,"x":500,"y":125,"pointer":1,"action":"down"})");
    ASSERT_TRUE(t);
    EXPECT_FLOAT_EQ(t->x, 0.5f);
    EXPECT_FLOAT_EQ(t->y, 0.25f);
    EXPECT_EQ(t->pointer, 1u);
    EXPECT_EQ(t->action, 0u);
    t = s.view_touch(R"({"generation":2,"x":2000,"y":-5,"pointer":0,"action":"move"})");
    ASSERT_TRUE(t);
    EXPECT_FLOAT_EQ(t->x, 1.0f);
    EXPECT_FLOAT_EQ(t->y, 0.0f);
    EXPECT_EQ(t->action, 2u);
    EXPECT_FALSE(s.view_touch(R"({"generation":1,"x":10,"y":10,"action":"up"})"));   // another session's
    present(2, "simple", false, 500, 400);
    EXPECT_FALSE(s.view_touch(R"({"generation":2,"x":10,"y":10,"action":"up"})"));   // no picture shown
    EXPECT_EQ(s.touches_dropped(), 2u);
}

TEST_F(Fixture, a_role_stream_by_its_lease) {
    start_session();
    for (const Role r : kRoles) EXPECT_FALSE(s.role_open(r));
    lease(1, "guidance", "granted");
    EXPECT_TRUE(s.role_open(Role::Guidance));
    lease(1, "guidance", "ducked");   // ducked plays: the audio service ducks it
    EXPECT_TRUE(s.role_open(Role::Guidance));
    lease(1, "guidance", "lost");     // silent at once (PRJ-T03)
    EXPECT_FALSE(s.role_open(Role::Guidance));
    lease(1, "radio", "granted");
    EXPECT_EQ(s.commands_dropped(), 1u);
}

TEST_F(Fixture, microphone_for_the_call_or_the_assistant) {
    start_session();
    lease(1, "media", "granted");
    lease(1, "guidance", "granted");
    lease(1, "system", "granted");
    EXPECT_FALSE(s.microphone_open());
    lease(1, "call", "granted");
    EXPECT_TRUE(s.microphone_open());
    lease(1, "call", "lost");
    EXPECT_FALSE(s.microphone_open());
    lease(1, "assistant", "granted");
    EXPECT_TRUE(s.microphone_open());
    s.engine_control(device_list(nullptr));
    EXPECT_FALSE(s.microphone_open());
}

TEST_F(Fixture, media_audio_on_the_assistant_while_it_holds_the_sound) {
    start_session();
    EXPECT_EQ(s.media_audio_role(), Role::Media);
    lease(1, "assistant", "granted");
    EXPECT_EQ(s.media_audio_role(), Role::Assistant);
    lease(1, "media", "granted");
    EXPECT_EQ(s.media_audio_role(), Role::Media);
}

TEST_F(Fixture, ended_by_the_person) {
    start_session();
    lease(3, "media", "granted");
    s.take_to_engine();
    s.manager_packet(R"({"command":"end","generation":3})");
    const auto e = s.take_to_engine();
    ASSERT_EQ(e.size(), 1u);
    EXPECT_EQ(object(e[0].body).str("action"), "disconnect_device");
    const auto m = s.take_to_manager();
    ASSERT_EQ(m.size(), 1u);
    EXPECT_EQ(object(m[0]).str("why"), "person");
    EXPECT_FALSE(s.role_open(Role::Media));
    s.engine_control(device_list("connected"));   // still there: not taken again
    EXPECT_TRUE(events(s).empty());
    s.engine_control(device_list(nullptr));
    EXPECT_EQ(events(s), (std::vector<std::string>{"detached"}));
}

TEST_F(Fixture, no_credential_takes_no_phone) {
    s.engine_control(R"({"action":"credential","state":"missing"})");
    auto m = s.take_to_manager();
    ASSERT_EQ(m.size(), 1u);
    EXPECT_EQ(object(m[0]).str("why"), "no_credential");
    s.engine_control(device_list("available"));
    m = s.take_to_manager();
    ASSERT_EQ(m.size(), 2u);
    EXPECT_EQ(object(m[0]).str("event"), "attached");
    EXPECT_EQ(object(m[1]).str("why"), "no_credential");
    EXPECT_TRUE(s.take_to_engine().empty());   // no connect_device
    EXPECT_FALSE(s.in_session());
    s.engine_control(device_list(nullptr));
    EXPECT_EQ(events(s), (std::vector<std::string>{"detached"}));
    // a manager that comes later learns it at once
    s.manager_connected();
    m = s.take_to_manager();
    ASSERT_EQ(m.size(), 2u);
    EXPECT_EQ(object(m[1]).str("why"), "no_credential");
}

TEST_F(Fixture, engine_lost_in_a_session) {
    start_session();
    lease(1, "call", "granted");
    s.engine_lost();
    const auto m = s.take_to_manager();
    ASSERT_EQ(m.size(), 1u);
    EXPECT_EQ(object(m[0]).str("why"), "engine");
    EXPECT_FALSE(s.role_open(Role::Call));
    EXPECT_FALSE(s.microphone_open());
    EXPECT_TRUE(s.lost());
}

TEST_F(Fixture, status_to_the_manager) {
    s.engine_status(R"({"channel":"media","message":"MediaPlaybackMetadata","text":"song: \"x\""})");
    EXPECT_TRUE(s.take_to_manager().empty());   // a status of no session
    start_session();
    s.engine_status(std::string(R"({"channel":"media","message":"MediaPlaybackMetadata","text":"song: \")") + kSong + R"(\" artist: \")" + kArtist + R"(\" duration_seconds: 200"})");
    s.engine_status(R"({"channel":"media","message":"MediaPlaybackStatus","text":"state: PLAYING media_source: \"x\""})");
    auto m = s.take_to_manager();
    ASSERT_EQ(m.size(), 2u);
    auto np = object(m[1]);
    EXPECT_EQ(np.str("event"), "now_playing");
    EXPECT_EQ(np.str("title"), kSong);
    EXPECT_EQ(np.str("artist"), kArtist);
    EXPECT_EQ(np.boolean("playing"), true);
    s.engine_status(R"({"channel":"navigation","message":"NavigationStatus","text":"status: ACTIVE"})");
    s.engine_status(std::string(R"({"channel":"navigation","message":"NavigationState","text":"steps { maneuver { type: TURN_NORMAL_LEFT } road { name: \")") + kRoad + R"(\" } } steps { maneuver { type: DESTINATION } road { name: \"Further\" } }"})");
    s.engine_status(R"({"channel":"navigation","message":"NavigationCurrentPosition","text":"step_distance { distance { meters: 350 display_value: \"350\" } }"})");
    m = s.take_to_manager();
    ASSERT_EQ(m.size(), 3u);
    auto nt = object(m[2]);
    EXPECT_EQ(nt.str("event"), "next_turn");
    EXPECT_EQ(nt.boolean("guiding"), true);
    EXPECT_EQ(nt.str("road"), kRoad);
    EXPECT_EQ(nt.whole_number("turn"), 7);
    EXPECT_EQ(nt.whole_number("distance_m"), 350);
    s.engine_status(R"({"channel":"phone","message":"PhoneStatus","text":"calls { phone_state: INCOMING call_duration_seconds: 0 caller_id: \"Someone\" } signal_strength: 3"})");
    s.engine_status(R"({"channel":"phone","message":"PhoneStatus","text":"calls { phone_state: IN_CALL call_duration_seconds: 4 }"})");
    s.engine_status(R"({"channel":"phone","message":"PhoneStatus","text":"signal_strength: 3"})");
    m = s.take_to_manager();
    ASSERT_EQ(m.size(), 2u);   // on once, then off
    EXPECT_EQ(object(m[0]).boolean("on"), true);
    EXPECT_EQ(object(m[1]).boolean("on"), false);
}

TEST_F(Fixture, nothing_of_the_phone_in_the_log) {
    start_session();
    s.engine_status(std::string(R"({"channel":"media","message":"MediaPlaybackMetadata","text":"song: \")") + kSong + R"(\" artist: \")" + kArtist + R"(\""})");
    s.engine_status(std::string(R"({"channel":"navigation","message":"NavigationState","text":"steps { road { name: \")") + kRoad + R"(\" } }"})");
    lease(1, "media", "granted");
    present(1, "full", true);
    s.manager_packet(R"({"command":"end","generation":1})");
    s.engine_control(device_list(nullptr));
    keep_logs();
    ASSERT_FALSE(logs.empty());
    for (const auto& l : logs)
        for (const char* secret : {kLabel, kId, kSong, kArtist, kRoad}) EXPECT_EQ(l.find(secret), std::string::npos) << l;
}

TEST_F(Fixture, the_car_at_each_session_and_never_a_position) {
    s.manager_packet(R"({"command":"car","driving":true,"night":true})");
    auto e = s.take_to_engine();
    ASSERT_EQ(e.size(), 1u);
    EXPECT_EQ(e[0].type, ToEngine::Sensor);
    const auto car = object(e[0].body);
    EXPECT_EQ(car.get("driving_status")->str("status"), "no_keyboard_input");
    EXPECT_EQ(car.get("night_mode")->boolean("enabled"), true);
    EXPECT_EQ(car.get("location"), nullptr);
    start_session();
    e = s.take_to_engine();
    ASSERT_EQ(e.size(), 1u);   // again for the session's sensor channel
    EXPECT_EQ(e[0].type, ToEngine::Sensor);
    s.manager_packet(R"({"command":"car","driving":false,"night":false})");
    e = s.take_to_engine();
    EXPECT_EQ(object(e[0].body).get("driving_status")->str("status"), "unrestricted");
}

TEST_F(Fixture, focus_through_the_manager) {
    start_session();
    s.engine_focus_request(R"({"id":7,"kind":"audio","request":"AUDIO_FOCUS_GAIN"})");
    const auto m = s.take_to_manager();
    ASSERT_EQ(m.size(), 1u);
    const auto f = object(m[0]);
    EXPECT_EQ(f.str("event"), "focus");
    EXPECT_EQ(f.whole_number("id"), 7);
    EXPECT_EQ(f.str("request"), "AUDIO_FOCUS_GAIN");
    s.manager_packet(R"({"command":"focus_reply","id":7,"state":"AUDIO_FOCUS_STATE_GAIN"})");
    s.manager_packet(R"({"command":"focus_reply","id":8,"focus":"NAV_FOCUS_NATIVE"})");
    const auto e = s.take_to_engine();
    ASSERT_EQ(e.size(), 2u);
    EXPECT_EQ(e[0].type, ToEngine::FocusReply);
    EXPECT_EQ(object(e[0].body).str("state"), "AUDIO_FOCUS_STATE_GAIN");
    EXPECT_EQ(object(e[1].body).str("focus"), "NAV_FOCUS_NATIVE");
    s.manager_gone();
    s.engine_focus_request(R"({"id":9,"kind":"audio","request":"AUDIO_FOCUS_GAIN"})");
    EXPECT_TRUE(s.take_to_manager().empty());   // the engine's default answers it
}

TEST_F(Fixture, commands_before_the_hello_and_of_another_version) {
    s.manager_connected();
    s.take_to_manager();
    s.manager_packet(R"({"command":"car","driving":false})");
    EXPECT_TRUE(s.take_to_engine().empty());
    s.manager_packet(R"({"command":"hello","version":2})");
    s.manager_packet(R"({"command":"car","driving":false})");
    EXPECT_TRUE(s.take_to_engine().empty());
    s.manager_packet("not json");
    EXPECT_EQ(s.commands_dropped(), 3u);
}

TEST_F(Fixture, a_new_manager_hears_the_session_and_holds_nothing) {
    start_session();
    lease(1, "media", "granted");
    present(1, "full", true);
    s.manager_gone();
    EXPECT_FALSE(s.role_open(Role::Media));
    EXPECT_FALSE(s.frames_on());
    s.manager_connected();
    EXPECT_EQ(events(s), (std::vector<std::string>{"hello", "attached", "negotiating", "session"}));
    s.manager_packet(R"({"command":"hello","version":1})");
    lease(1, "media", "granted");   // the new manager counts from 1 again
    EXPECT_TRUE(s.role_open(Role::Media));
}

TEST(Configuration, no_location_and_the_size_asked) {
    Settings big;
    big.width = 1280;
    big.height = 720;
    const std::string c = configuration(big);
    const auto v = json::parse(c);
    ASSERT_TRUE(v) << c;
    EXPECT_NE(c.find("VIDEO_1280x720"), std::string::npos);
    EXPECT_NE(c.find("AUDIO_STREAM_TELEPHONY"), std::string::npos);
    EXPECT_EQ(c.find("LOCATION"), std::string::npos);
    EXPECT_EQ(c.find("GPS"), std::string::npos);
    EXPECT_FALSE(Settings::size_known(1000, 500));
}

// Engine patch 0012: the manager's media (play, pause alone: D3) reaches the engine as a key, in this session alone.
TEST_F(Fixture, media_to_the_engine_as_a_key) {
    s.manager_packet(R"({"command":"media","generation":1,"play":true})");
    EXPECT_TRUE(s.take_to_engine().empty());   // no session: dropped
    start_session();
    s.take_to_engine();
    s.manager_packet(R"({"command":"media","generation":1,"play":true})");
    s.manager_packet(R"({"command":"media","generation":1,"play":false})");
    s.manager_packet(R"({"command":"media","generation":4,"play":true})");   // another session's
    s.manager_packet(R"({"command":"media","generation":1})");               // neither play nor pause
    const auto e = s.take_to_engine();
    ASSERT_EQ(e.size(), 2u);
    EXPECT_EQ(e[0].type, ToEngine::Key);
    EXPECT_EQ(object(e[0].body).str("key"), "play");
    EXPECT_EQ(e[1].type, ToEngine::Key);
    EXPECT_EQ(object(e[1].body).str("key"), "pause");
}

// Engine patches 0011 and 0012: the phone is offered its three status services (navigation as enums, never a
// picture) and the two media keys, and nothing else is asked of it.
TEST_F(Fixture, the_configuration_offers_the_status_and_two_keys) {
    const auto c = object(configuration(Settings{}));
    const auto* channels = c.get("channels");
    ASSERT_NE(channels, nullptr);
    std::map<int64_t, const json::Value*> by_id;
    for (const auto& ch : channels->items) by_id[ch.whole_number("id").value_or(-1)] = &ch;
    ASSERT_TRUE(by_id.count(12) && by_id.count(13) && by_id.count(14));
    const auto* nav = by_id[12]->get("navigation_status_service");
    ASSERT_NE(nav, nullptr);
    EXPECT_EQ(nav->str("type"), "ENUM");
    EXPECT_EQ(nav->get("image_options"), nullptr);
    EXPECT_NE(by_id[13]->get("media_playback_service"), nullptr);
    EXPECT_NE(by_id[14]->get("phone_status_service"), nullptr);
    EXPECT_EQ(by_id.count(15), 0u);   // no media browser
    const auto* input = by_id[8]->get("input_source_service");
    ASSERT_NE(input, nullptr);
    const auto* keys = input->get("keycodes_supported");
    ASSERT_NE(keys, nullptr);
    ASSERT_EQ(keys->items.size(), 2u);
    EXPECT_EQ(keys->items[0].number, 126);
    EXPECT_EQ(keys->items[1].number, 127);
}

TEST(Margins, declared_to_the_phone_when_they_fit) {
    Settings s;
    s.width = 1280, s.height = 720, s.height_margin = 320;
    ASSERT_TRUE(s.margins_fit());
    const auto c = object(configuration(s));
    const json::Value* video = nullptr;
    for (const auto& ch : c.get("channels")->items)
        if (ch.whole_number("id").value_or(-1) == 3) video = &ch.get("media_sink_service")->get("video_configs")->items.at(0);
    ASSERT_NE(video, nullptr);
    EXPECT_EQ(video->whole_number("height_margin"), 320);
    EXPECT_EQ(video->whole_number("width_margin"), 0);
    s.height_margin = 321;   // half on each side
    EXPECT_FALSE(s.margins_fit());
    s.height_margin = 720;   // nothing left
    EXPECT_FALSE(s.margins_fit());
}

