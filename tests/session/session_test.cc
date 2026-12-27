// The manager's rules and its messages' reader alone, with a clock of the test's (impl/Session, impl/Json): no process,
// no socket, no TIPC. session_test [CASE]. Apache-2.0.
#include "impl/Json.hh"
#include "impl/Session.hh"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#define CHECK(c) do { if (!(c)) { std::fprintf(stderr, "Failed at %d: %s\n", __LINE__, #c); std::exit(1); } } while (false)

using prj::json::Object;

namespace {

const auto T0 = prj::Clock::time_point{} + std::chrono::hours(1);
constexpr auto MEDIA = system_android_auto_ProjectionRole_ProjectionRole_PROJECTION_MEDIA;
constexpr auto GRANTED = system_android_auto_ProjectionLease_ProjectionLease_PROJECTION_GRANTED;
constexpr auto ASKED = system_android_auto_ProjectionLease_ProjectionLease_PROJECTION_ASKED;
constexpr auto LEASE_NONE = system_android_auto_ProjectionLease_ProjectionLease_PROJECTION_LEASE_NONE;
constexpr auto READY = system_android_auto_ProjectionPhase_ProjectionPhase_PROJECTION_READY;
constexpr auto GUIDANCE = system_android_auto_ProjectionRole_ProjectionRole_PROJECTION_GUIDANCE;
constexpr auto SYSTEM = system_android_auto_ProjectionRole_ProjectionRole_PROJECTION_SYSTEM;
using Ask = prj::AudioAsk;

Object msg(const std::string& text) {
    auto o = Object::parse(text);
    if (!o) std::fprintf(stderr, "not a message: %s\n", text.c_str());
    CHECK(o.has_value());
    return *o;
}

system_android_auto_ProjectionLease lease(const prj::Session& s, system_android_auto_ProjectionRole r) {
    for (size_t i = 0; i < s.state().roles_count; ++i) if (s.state().roles[i].role == r) return s.state().roles[i].lease;
    return LEASE_NONE;
}

// A session in READY, the bridge's hello said
prj::Session ready(std::vector<std::string>* log = nullptr, const std::string& label = "Stand-in phone 7") {
    prj::Session s([log](const std::string& line) { if (log) log->push_back(line); });
    s.connected();
    s.event(msg(R"({"event":"hello","version":1})"), T0);
    s.event(msg(R"({"event":"attached","transport":"usb"})"), T0);
    s.event(msg(R"({"event":"session","phone":")" + label + R"(","width":1280,"height":720})"), T0);
    CHECK(s.state().phase == READY);
    s.take_commands();
    return s;
}

bool has(const std::vector<std::string>& v, const std::string& part) {
    for (const auto& x : v) if (x.find(part) != std::string::npos) return true;
    return false;
}

void json_reads_flat_objects() {
    auto o = msg(R"( { "a" : "x\"y\\z\n" , "n": 42, "t": true, "f": false, "u": "\u00e9\ud83d\ude00" } )");
    CHECK(o.text("a") == "x\"y\\z\n");
    CHECK(o.number("n") == 42u);
    CHECK(o.flag("t") == true && o.flag("f") == false);
    CHECK(o.text("u") == "\xc3\xa9\xf0\x9f\x98\x80");
    CHECK(!o.number("a") && !o.flag("n") && o.text("n", "none") == "none");
    CHECK(Object::parse("{}").has_value());
    // The controls: what is not one flat object
    for (const char* bad : {"", "[]", "{", R"({"a":{"b":1}})", R"({"a":[1]})", R"({"a":1,"a":2})", R"({"a":1} x)",
                            R"({"a":"\ud83d"})", R"({"a":nul})", R"({"a":01})", "{\"a\":\"\x01\"}", R"({a:1})"})
        CHECK(!Object::parse(bad).has_value());
    // Numbers: whole and in range only
    CHECK(!msg(R"({"n":-1})").number("n") && !msg(R"({"n":1.5})").number("n") && !msg(R"({"n":4294967296})").number("n"));
    CHECK(msg(R"({"n":4294967295})").number("n") == 4294967295u);
}

void json_writes_what_it_reads() {
    const std::string out = Object().set("b", "q\"\\\x01").set("a", 7u).set("c", true).dump();
    CHECK(out == R"({"a":7,"b":"q\"\\\u0001","c":true})");
    const auto back = msg(out);
    CHECK(back.text("b") == "q\"\\\x01" && back.number("a") == 7u && back.flag("c") == true);
}

// The wait for the audio service ends before the engine's own 500 ms: nothing of ours can come after the engine's default
void focus_wait_ends_before_the_engine() {
    auto s = ready();
    s.event(msg(R"({"event":"focus","id":3,"kind":"audio","request":"AUDIO_FOCUS_GAIN"})"), T0);
    CHECK(lease(s, MEDIA) == ASKED);
    s.tick(T0 + std::chrono::milliseconds(449));
    CHECK(lease(s, MEDIA) == ASKED);
    s.tick(T0 + prj::kFocusWait);
    CHECK(lease(s, MEDIA) == LEASE_NONE);
    CHECK(prj::kFocusWait < std::chrono::milliseconds(500));
    CHECK(s.lease(MEDIA, GRANTED) == prj::Said::Refused);
    CHECK(s.take_commands().empty());
}

void answered_in_time() {
    auto s = ready();
    s.event(msg(R"({"event":"focus","id":3,"kind":"audio","request":"AUDIO_FOCUS_GAIN"})"), T0);
    s.tick(T0 + std::chrono::milliseconds(400));
    CHECK(s.lease(MEDIA, GRANTED) == prj::Said::Ok);
    const auto c = s.take_commands();
    CHECK(c.size() == 2);
    CHECK(c[0] == R"({"command":"focus_reply","id":3,"state":"AUDIO_FOCUS_STATE_GAIN"})");
    CHECK(has(c, R"("command":"lease")"));
    s.tick(T0 + std::chrono::seconds(10));
    CHECK(lease(s, MEDIA) == GRANTED);   // a grant is not taken back by the clock
}

// A second request of one role before the answer: the later one is answered, the earlier one gets the engine's default
void later_request_takes_the_place() {
    auto s = ready();
    s.event(msg(R"({"event":"focus","id":3,"kind":"audio","request":"AUDIO_FOCUS_GAIN"})"), T0);
    s.event(msg(R"({"event":"focus","id":4,"kind":"audio","request":"AUDIO_FOCUS_GAIN"})"), T0 + std::chrono::milliseconds(300));
    s.tick(T0 + std::chrono::milliseconds(600));
    CHECK(lease(s, MEDIA) == ASKED);
    CHECK(s.lease(MEDIA, GRANTED) == prj::Said::Ok);
    const auto c = s.take_commands();
    CHECK(has(c, R"("id":4)") && !has(c, R"("id":3)"));
}

// Texts too long for their field are cut at a character's edge, never inside one
void labels_cut_at_a_character() {
    std::string label(46, 'a');
    label += "\xc3\xa9\xc3\xa9";   // 50 bytes; the field holds 47
    auto s = ready(nullptr, label);
    const std::string got = s.state().phone;
    CHECK(got.size() == 46);
    CHECK(got == std::string(46, 'a'));
}

// Messages of the bridge before its hello, or of another version, are not read
void hello_first() {
    prj::Session s;
    s.connected();
    s.event(msg(R"({"event":"attached","transport":"usb"})"), T0);
    CHECK(s.state().phase == system_android_auto_ProjectionPhase_ProjectionPhase_PROJECTION_IDLE);
    s.event(msg(R"({"event":"hello","version":2})"), T0);
    s.event(msg(R"({"event":"attached","transport":"usb"})"), T0);
    CHECK(s.state().phase == system_android_auto_ProjectionPhase_ProjectionPhase_PROJECTION_IDLE);
    s.event(msg(R"({"event":"hello","version":1})"), T0);
    s.event(msg(R"({"event":"attached","transport":"usb"})"), T0);
    CHECK(s.state().phase == system_android_auto_ProjectionPhase_ProjectionPhase_PROJECTION_ATTACHED);
}

// A failure is the engine's that said it: a new engine's hello ends it, whatever it was, and a phone still plugged in is
// taken (the car given its key starts the bridge again); the control, the same engine: the failure stays
void a_new_engine_ends_a_failure() {
    constexpr auto IDLE = system_android_auto_ProjectionPhase_ProjectionPhase_PROJECTION_IDLE;
    constexpr auto FAILED = system_android_auto_ProjectionPhase_ProjectionPhase_PROJECTION_FAILED;
    for (const char* why : {"no_credential", "handshake", "size", "transport"}) {
        prj::Session s;
        s.connected();
        s.event(msg(R"({"event":"hello","version":1})"), T0);
        s.event(msg(std::string(R"({"event":"ended","why":")") + why + R"("})"), T0);
        s.event(msg(R"({"event":"attached","transport":"usb"})"), T0);
        CHECK(s.state().phase == FAILED);   // the same engine: nothing is taken
        s.gone();
        s.connected();
        s.event(msg(R"({"event":"hello","version":1})"), T0);
        CHECK(s.state().phase == IDLE);
        s.event(msg(R"({"event":"attached","transport":"usb"})"), T0);
        s.event(msg(R"({"event":"session","phone":"Stand-in phone 7","width":1280,"height":720})"), T0);
        CHECK(s.state().phase == READY);
    }
}

// Without the bridge, nothing is queued for it: a bridge that comes later gets its hello first
void nothing_queued_without_a_bridge() {
    prj::Session s;
    CHECK(s.car(false, true) == prj::Said::Ok);
    CHECK(s.take_commands().empty());
    s.connected();
    const auto c = s.take_commands();
    CHECK(c.size() == 2);
    CHECK(c[0] == R"({"command":"hello","version":1})");
    CHECK(c[1] == R"({"command":"car","driving":false,"night":true})");
}

// The log has phases and sizes, never the label (AA-T05); the control: the log is written at all
void log_has_no_label() {
    std::vector<std::string> log;
    auto s = ready(&log);
    s.event(msg(R"({"event":"now_playing","title":"Stand-in song","artist":"Stand-in band","playing":true})"), T0);
    s.event(msg(R"({"event":"next_turn","guiding":true,"road":"Stand-in road","distance_m":5,"turn":2})"), T0);
    s.event(msg(R"({"event":"ended","why":"transport"})"), T0);
    CHECK(has(log, "1280x720"));
    CHECK(has(log, "transport"));
    CHECK(!has(log, "Stand-in"));
}

// What the audio service is asked: a lease when the phone asks its focus (a prompt's as such), System's for the
// session; given back when the engine has answered by itself, when the phone gives its focus back (System stays the
// session's), and at the end
void audio_asked_and_given_back() {
    auto s = ready();
    CHECK((s.take_audio() == std::vector<Ask>{{Ask::Kind::Request, SYSTEM, Ask::Mode::Gain}}));
    s.event(msg(R"({"event":"focus","id":3,"kind":"audio","request":"AUDIO_FOCUS_GAIN"})"), T0);
    CHECK((s.take_audio() == std::vector<Ask>{{Ask::Kind::Request, MEDIA, Ask::Mode::Gain}}));
    s.event(msg(R"({"event":"focus","id":4,"kind":"audio","request":"AUDIO_FOCUS_GAIN_TRANSIENT_MAY_DUCK"})"), T0);
    CHECK((s.take_audio() == std::vector<Ask>{{Ask::Kind::Request, GUIDANCE, Ask::Mode::MayDuck}}));
    s.tick(T0 + prj::kFocusWait);
    const auto late = s.take_audio();
    CHECK(late.size() == 2);
    for (const auto& a : late) CHECK(a.kind == Ask::Kind::Release && (a.role == MEDIA || a.role == GUIDANCE));
    s.event(msg(R"({"event":"focus","id":5,"kind":"audio","request":"AUDIO_FOCUS_GAIN"})"), T0 + prj::kFocusWait);
    s.take_audio();
    CHECK(s.lease(MEDIA, GRANTED) == prj::Said::Ok);
    CHECK(s.lease(SYSTEM, GRANTED) == prj::Said::Ok);
    s.event(msg(R"({"event":"focus","id":6,"kind":"audio","request":"AUDIO_FOCUS_RELEASE"})"), T0 + prj::kFocusWait);
    CHECK((s.take_audio() == std::vector<Ask>{{Ask::Kind::Release, MEDIA, Ask::Mode::Gain}}));
    CHECK(lease(s, SYSTEM) == GRANTED);
    CHECK(s.end() == prj::Said::Ok);
    CHECK((s.take_audio() == std::vector<Ask>{{Ask::Kind::Release, SYSTEM, Ask::Mode::Gain}}));
}

}  // namespace

int main(int argc, char** argv) {
    const std::map<std::string, void (*)()> cases = {
        {"a_new_engine_ends_a_failure", a_new_engine_ends_a_failure},
        {"answered_in_time", answered_in_time},
        {"audio_asked_and_given_back", audio_asked_and_given_back},
        {"focus_wait_ends_before_the_engine", focus_wait_ends_before_the_engine},
        {"hello_first", hello_first},
        {"json_reads_flat_objects", json_reads_flat_objects},
        {"json_writes_what_it_reads", json_writes_what_it_reads},
        {"labels_cut_at_a_character", labels_cut_at_a_character},
        {"later_request_takes_the_place", later_request_takes_the_place},
        {"log_has_no_label", log_has_no_label},
        {"nothing_queued_without_a_bridge", nothing_queued_without_a_bridge},
    };
    const char* only = argc > 1 ? argv[1] : std::getenv("PRJ_CASE");
    int ran = 0;
    for (const auto& [name, fn] : cases) {
        if (only && *only && name != only) continue;
        std::fprintf(stderr, "case %s\n", name.c_str());
        fn();
        ++ran;
    }
    CHECK(ran > 0);
    std::fprintf(stderr, "%d cases passed\n", ran);
    return 0;
}
