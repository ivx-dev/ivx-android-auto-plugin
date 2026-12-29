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

constexpr auto IDLE_ = system_android_auto_ProjectionPhase_ProjectionPhase_PROJECTION_IDLE;
constexpr auto ATTACHED_ = system_android_auto_ProjectionPhase_ProjectionPhase_PROJECTION_ATTACHED;
constexpr auto RELEASING_ = system_android_auto_ProjectionPhase_ProjectionPhase_PROJECTION_RELEASING;
constexpr auto DISCONNECTED_ = system_android_auto_ProjectionPhase_ProjectionPhase_PROJECTION_DISCONNECTED;
constexpr auto FAILED_ = system_android_auto_ProjectionPhase_ProjectionPhase_PROJECTION_FAILED;
constexpr auto CALL = system_android_auto_ProjectionRole_ProjectionRole_PROJECTION_CALL;
constexpr auto LOST = system_android_auto_ProjectionLease_ProjectionLease_PROJECTION_LOST;

// S02: the person's End is a phase of its own while the phone stays (not idle: "Plug in your phone" would be untrue);
// Connect asks the bridge for the phone again and is the next generation; the phone's leaving is idle
void the_persons_end_then_connect() {
    auto s = ready();
    CHECK(s.connect() == prj::Said::Refused);                   // in a session: nothing to connect
    CHECK(s.end() == prj::Said::Ok);
    CHECK(s.state().phase == RELEASING_);
    s.event(msg(R"({"event":"ended","why":"person"})"), T0);
    CHECK(s.state().phase == DISCONNECTED_);
    CHECK(s.end() == prj::Said::Refused);
    s.take_commands();
    CHECK(s.connect() == prj::Said::Ok);
    CHECK(s.state().phase == ATTACHED_);                        // "Starting Android Auto" at once
    CHECK((s.take_commands() == std::vector<std::string>{R"({"command":"connect"})"}));
    s.event(msg(R"({"event":"attached","transport":"usb"})"), T0);   // the bridge confirms
    s.event(msg(R"({"event":"negotiating"})"), T0);
    s.event(msg(R"({"event":"session","phone":"Stand-in phone 7","width":1280,"height":720})"), T0);
    CHECK(s.state().phase == READY && s.state().generation == 2);
    // the person's End, then the phone unplugged: idle, and Connect has nothing to start
    s.end();
    s.event(msg(R"({"event":"ended","why":"person"})"), T0);
    s.event(msg(R"({"event":"detached"})"), T0);
    CHECK(s.state().phase == IDLE_);
    CHECK(s.connect() == prj::Said::Refused);
}

// The bridge gave up taking the phone again after its tries: failed(transport), and Connect asks again; a failure of
// another kind is not the person's to retry
void connect_after_the_bridge_gave_up() {
    auto s = ready();
    s.event(msg(R"({"event":"ended","why":"phone"})"), T0);
    s.event(msg(R"({"event":"ended","why":"transport"})"), T0);
    CHECK(s.state().phase == FAILED_);
    CHECK(s.connect() == prj::Said::Ok);
    CHECK(s.state().phase == ATTACHED_ && s.state().problem == system_android_auto_ProjectionProblem_ProjectionProblem_PROJECTION_NO_PROBLEM);
    s.event(msg(R"({"event":"ended","why":"handshake"})"), T0);
    CHECK(s.connect() == prj::Said::Refused);
}

// A new bridge (restarted) does not know of the person's End: the manager takes what it says, from idle
void a_new_bridge_forgets_the_end() {
    auto s = ready();
    s.end();
    s.event(msg(R"({"event":"ended","why":"person"})"), T0);
    s.gone();
    CHECK(s.state().phase == DISCONNECTED_);
    s.connected();
    s.event(msg(R"({"event":"hello","version":1})"), T0);
    CHECK(s.state().phase == IDLE_);
    s.event(msg(R"({"event":"attached","transport":"usb"})"), T0);
    CHECK(s.state().phase == ATTACHED_);
}

// The End while the phone is still being taken (attached, negotiating): the bridge is told without a generation, for
// there is no session to name; in a session it names the session's (CON-T08)
void end_before_the_session() {
    prj::Session s;
    s.connected();
    s.event(msg(R"({"event":"hello","version":1})"), T0);
    s.event(msg(R"({"event":"attached","transport":"usb"})"), T0);
    s.take_commands();
    CHECK(s.end() == prj::Said::Ok);
    CHECK((s.take_commands() == std::vector<std::string>{R"({"command":"end"})"}));
    auto r = ready();
    CHECK(r.end() == prj::Said::Ok);
    CHECK((r.take_commands() == std::vector<std::string>{R"({"command":"end","generation":1})"}));
}

// S08: the phone asks its focus as it connects, before the session is ready: held, and answered from the audio service
// when the session comes, within the 450 ms from its asking; a request held longer is the engine's (its default)
void focus_held_for_its_time() {
    prj::Session s;
    s.connected();
    s.event(msg(R"({"event":"hello","version":1})"), T0);
    s.event(msg(R"({"event":"attached","transport":"usb"})"), T0);
    s.event(msg(R"({"event":"negotiating"})"), T0);
    s.take_commands();
    s.event(msg(R"({"event":"focus","id":4,"kind":"audio","request":"AUDIO_FOCUS_GAIN"})"), T0);
    s.event(msg(R"({"event":"focus","id":5,"kind":"nav","request":"NAV_FOCUS_PROJECTED"})"), T0);
    CHECK(s.take_commands().empty());                         // not LOSS at once
    CHECK(s.take_audio().empty());
    const auto later = T0 + std::chrono::milliseconds(200);
    s.event(msg(R"({"event":"session","phone":"Stand-in phone 7","width":1280,"height":720})"), later);
    CHECK(lease(s, MEDIA) == ASKED);
    CHECK((s.take_audio() == std::vector<Ask>{{Ask::Kind::Request, SYSTEM, Ask::Mode::Gain}, {Ask::Kind::Request, MEDIA, Ask::Mode::Gain}}));
    CHECK((s.take_commands() == std::vector<std::string>{R"({"command":"focus_reply","focus":"NAV_FOCUS_PROJECTED","id":5})"}));
    CHECK(s.lease(MEDIA, GRANTED) == prj::Said::Ok);
    CHECK(has(s.take_commands(), R"({"command":"focus_reply","id":4,"state":"AUDIO_FOCUS_STATE_GAIN"})"));
    // its time counts from its asking: 450 ms after it, the engine has answered
    s.tick(T0 + prj::kFocusWait);
    // held past its time: nothing is said, nothing asked
    prj::Session t;
    t.connected();
    t.event(msg(R"({"event":"hello","version":1})"), T0);
    t.event(msg(R"({"event":"attached","transport":"usb"})"), T0);
    t.take_commands();
    t.event(msg(R"({"event":"focus","id":4,"kind":"audio","request":"AUDIO_FOCUS_GAIN"})"), T0);
    t.event(msg(R"({"event":"session","phone":"Stand-in phone 7","width":1280,"height":720})"), T0 + prj::kFocusWait);
    CHECK(lease(t, MEDIA) == LEASE_NONE);
    CHECK((t.take_audio() == std::vector<Ask>{{Ask::Kind::Request, SYSTEM, Ask::Mode::Gain}}));
    CHECK(t.take_commands().empty());
    // and a request held while the start ended is dropped with it: the engine's default
    prj::Session u;
    u.connected();
    u.event(msg(R"({"event":"hello","version":1})"), T0);
    u.event(msg(R"({"event":"attached","transport":"usb"})"), T0);
    u.event(msg(R"({"event":"focus","id":4,"kind":"audio","request":"AUDIO_FOCUS_GAIN"})"), T0);
    u.event(msg(R"({"event":"detached"})"), T0);
    u.event(msg(R"({"event":"attached","transport":"usb"})"), T0);
    u.event(msg(R"({"event":"session","phone":"Stand-in phone 7","width":1280,"height":720})"), T0);
    CHECK(lease(u, MEDIA) == LEASE_NONE);
}

// The audio service restarted (with PipeWire): what it granted is lost at once; when it is back, each role the phone
// still holds, and System's, is asked again, and the session goes on. No engine waits: no focus reply is sent. A role
// the phone gave back meanwhile is not asked.
void audio_back_asks_again() {
    auto s = ready();
    s.event(msg(R"({"event":"focus","id":3,"kind":"audio","request":"AUDIO_FOCUS_GAIN"})"), T0);
    CHECK(s.lease(MEDIA, GRANTED) == prj::Said::Ok);
    CHECK(s.lease(SYSTEM, GRANTED) == prj::Said::Ok);
    s.event(msg(R"({"event":"calling","on":true})"), T0);
    s.event(msg(R"({"event":"focus","id":4,"kind":"audio","request":"AUDIO_FOCUS_GAIN_TRANSIENT"})"), T0);
    CHECK(s.lease(CALL, GRANTED) == prj::Said::Ok);
    s.take_commands();
    s.take_audio();
    CHECK(!s.audio_wanted());
    s.audio_gone();
    CHECK(lease(s, MEDIA) == LOST && lease(s, SYSTEM) == LOST && lease(s, CALL) == LOST);
    CHECK(s.audio_wanted());
    // the phone gives back all it holds while the service is away (System is the session's), then asks media anew
    s.event(msg(R"({"event":"focus","id":5,"kind":"audio","request":"AUDIO_FOCUS_RELEASE"})"), T0);
    s.take_commands();
    s.take_audio();
    s.event(msg(R"({"event":"focus","id":6,"kind":"audio","request":"AUDIO_FOCUS_GAIN"})"), T0);   // and media again
    s.take_audio();
    s.audio_back();
    CHECK((s.take_audio() == std::vector<Ask>{{Ask::Kind::Request, SYSTEM, Ask::Mode::Gain}}));   // the call given back, media asked
    CHECK(!s.audio_wanted());
    CHECK(s.lease(SYSTEM, GRANTED) == prj::Said::Ok);
    const auto c = s.take_commands();
    CHECK((c == std::vector<std::string>{R"({"command":"lease","generation":1,"lease":"granted","role":"system"})"}));
    // the simple way: the service goes and comes back, the phone holding media
    auto t = ready();
    t.event(msg(R"({"event":"focus","id":3,"kind":"audio","request":"AUDIO_FOCUS_GAIN"})"), T0);
    CHECK(t.lease(MEDIA, GRANTED) == prj::Said::Ok);
    t.audio_gone();
    t.take_audio();
    t.take_commands();
    t.audio_back();
    CHECK((t.take_audio() == std::vector<Ask>{{Ask::Kind::Request, MEDIA, Ask::Mode::Gain}, {Ask::Kind::Request, SYSTEM, Ask::Mode::Gain}}));
    CHECK(t.lease(MEDIA, GRANTED) == prj::Said::Ok);
    const auto d = t.take_commands();
    CHECK((d == std::vector<std::string>{R"({"command":"lease","generation":1,"lease":"granted","role":"media"})"}));   // no focus reply
    CHECK(lease(t, MEDIA) == GRANTED);
    // after the session's end there is nothing to ask
    auto u = ready();
    CHECK(u.lease(SYSTEM, GRANTED) == prj::Said::Ok);
    u.audio_gone();
    u.end();
    CHECK(!u.audio_wanted());
}

// The connection is the phone on its cable (0.2.2): it begins with the first session, outlasts the session's end, a failure and
// the person's Disconnect, and is over when the phone is unplugged. The next plug is the next one.
void connection_is_the_cable() {
    const std::string session = R"({"event":"session","phone":"Stand-in phone 7","width":1280,"height":720})";
    prj::Session s;
    s.connected();
    s.event(msg(R"({"event":"hello","version":1})"), T0);
    CHECK(s.state().connection == 0);
    s.event(msg(R"({"event":"attached","transport":"usb"})"), T0);
    s.event(msg(R"({"event":"negotiating"})"), T0);
    CHECK(s.state().connection == 0);   // not allowed on the phone yet: nothing of it is to be shown
    s.event(msg(session), T0);
    CHECK(s.state().connection == 1);
    CHECK(s.show(system_android_auto_ProjectionClass_ProjectionClass_PROJECTION_FULL, 1280, 338) == prj::Said::Ok);
    CHECK(s.withdraw() == prj::Said::Ok && s.state().connection == 1);
    s.event(msg(R"({"event":"ended","why":"phone"})"), T0);
    CHECK(s.state().connection == 1);
    s.event(msg(R"({"event":"attached","transport":"usb"})"), T0);
    s.event(msg(session), T0);
    CHECK(s.state().generation == 2 && s.state().connection == 1);
    CHECK(s.end() == prj::Said::Ok);
    s.event(msg(R"({"event":"ended","why":"person"})"), T0);
    CHECK(s.state().connection == 1);
    CHECK(s.connect() == prj::Said::Ok);
    s.event(msg(session), T0);
    s.event(msg(R"({"event":"ended","why":"transport"})"), T0);
    CHECK(s.state().connection == 1);
    s.take_changed();
    s.event(msg(R"({"event":"detached"})"), T0);
    CHECK(s.state().connection == 0 && s.take_changed());
    s.event(msg(R"({"event":"attached","transport":"usb"})"), T0);
    CHECK(s.state().connection == 0);
    s.event(msg(session), T0);
    CHECK(s.state().connection == 2);
    // A phone that is refused was never shown
    prj::Session r;
    r.connected();
    r.event(msg(R"({"event":"hello","version":1})"), T0);
    r.event(msg(R"({"event":"attached","transport":"usb"})"), T0);
    r.event(msg(R"({"event":"ended","why":"handshake"})"), T0);
    CHECK(r.state().connection == 0);
}

// The engine goes under a phone and another finds it again on the same cable: the same connection. When none does in time, or
// the phone was unplugged meanwhile, it is over.
void connection_over_an_engine() {
    const std::string hello = R"({"event":"hello","version":1})", attached = R"({"event":"attached","transport":"usb"})";
    const auto late = T0 + prj::kEngineBack;
    auto s = ready();
    s.gone(T0);
    s.tick(late - std::chrono::milliseconds(1));
    CHECK(s.state().connection == 1);
    s.connected();
    s.event(msg(hello), T0);
    s.event(msg(attached), T0);
    s.tick(late + std::chrono::minutes(1));   // found again: nothing is waited for
    CHECK(s.state().connection == 1);
    s.event(msg(R"({"event":"session","phone":"Stand-in phone 7","width":1280,"height":720})"), T0);
    CHECK(s.state().generation == 2 && s.state().connection == 1);
    auto t = ready();
    t.gone(T0);
    t.connected();
    t.event(msg(hello), T0);   // the new engine finds no phone, and says nothing of one
    t.take_changed();
    t.tick(late);
    CHECK(t.state().connection == 0 && t.take_changed());
    auto u = ready();
    u.event(msg(R"({"event":"ended","why":"phone"})"), T0);   // no session, and the engine goes
    u.gone(T0);
    u.tick(late);
    CHECK(u.state().connection == 0);
}

}  // namespace

int main(int argc, char** argv) {
    const std::map<std::string, void (*)()> cases = {
        {"a_new_bridge_forgets_the_end", a_new_bridge_forgets_the_end},
        {"a_new_engine_ends_a_failure", a_new_engine_ends_a_failure},
        {"audio_back_asks_again", audio_back_asks_again},
        {"connection_is_the_cable", connection_is_the_cable},
        {"connection_over_an_engine", connection_over_an_engine},
        {"connect_after_the_bridge_gave_up", connect_after_the_bridge_gave_up},
        {"end_before_the_session", end_before_the_session},
        {"focus_held_for_its_time", focus_held_for_its_time},
        {"the_persons_end_then_connect", the_persons_end_then_connect},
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
