// The manager's rules (Session.hh). Apache-2.0.
#include "impl/Session.hh"

#include <cstring>

namespace prj {
namespace {

// The model's names, short
constexpr Phase IDLE = system_android_auto_ProjectionPhase_ProjectionPhase_PROJECTION_IDLE;
constexpr Phase ATTACHED = system_android_auto_ProjectionPhase_ProjectionPhase_PROJECTION_ATTACHED;
constexpr Phase NEGOTIATING = system_android_auto_ProjectionPhase_ProjectionPhase_PROJECTION_NEGOTIATING;
constexpr Phase READY = system_android_auto_ProjectionPhase_ProjectionPhase_PROJECTION_READY;
constexpr Phase PRESENTING = system_android_auto_ProjectionPhase_ProjectionPhase_PROJECTION_PRESENTING;
constexpr Phase RELEASING = system_android_auto_ProjectionPhase_ProjectionPhase_PROJECTION_RELEASING;
constexpr Phase FAILED = system_android_auto_ProjectionPhase_ProjectionPhase_PROJECTION_FAILED;
constexpr Phase DISCONNECTED = system_android_auto_ProjectionPhase_ProjectionPhase_PROJECTION_DISCONNECTED;

constexpr Problem NO_PROBLEM = system_android_auto_ProjectionProblem_ProjectionProblem_PROJECTION_NO_PROBLEM;
constexpr Problem NO_CREDENTIAL = system_android_auto_ProjectionProblem_ProjectionProblem_PROJECTION_NO_CREDENTIAL;
constexpr Problem ENGINE = system_android_auto_ProjectionProblem_ProjectionProblem_PROJECTION_ENGINE;
constexpr Problem HANDSHAKE = system_android_auto_ProjectionProblem_ProjectionProblem_PROJECTION_HANDSHAKE;
constexpr Problem SIZE = system_android_auto_ProjectionProblem_ProjectionProblem_PROJECTION_SIZE;
constexpr Problem TRANSPORT = system_android_auto_ProjectionProblem_ProjectionProblem_PROJECTION_TRANSPORT;

constexpr auto NO_TRANSPORT = system_android_auto_ProjectionTransport_ProjectionTransport_PROJECTION_TRANSPORT_UNKNOWN;
constexpr auto USB = system_android_auto_ProjectionTransport_ProjectionTransport_PROJECTION_USB;
constexpr auto WIFI = system_android_auto_ProjectionTransport_ProjectionTransport_PROJECTION_WIFI;

constexpr Shown NONE = system_android_auto_ProjectionClass_ProjectionClass_PROJECTION_CLASS_NONE;
constexpr Shown CARD = system_android_auto_ProjectionClass_ProjectionClass_PROJECTION_CARD;
constexpr Shown SIMPLE = system_android_auto_ProjectionClass_ProjectionClass_PROJECTION_SIMPLE;
constexpr Shown FULL = system_android_auto_ProjectionClass_ProjectionClass_PROJECTION_FULL;

constexpr Role MEDIA = system_android_auto_ProjectionRole_ProjectionRole_PROJECTION_MEDIA;
constexpr Role GUIDANCE = system_android_auto_ProjectionRole_ProjectionRole_PROJECTION_GUIDANCE;
constexpr Role SYSTEM = system_android_auto_ProjectionRole_ProjectionRole_PROJECTION_SYSTEM;
constexpr Role CALL = system_android_auto_ProjectionRole_ProjectionRole_PROJECTION_CALL;
constexpr Role ASSISTANT = system_android_auto_ProjectionRole_ProjectionRole_PROJECTION_ASSISTANT;
constexpr Role kRoles[] = {MEDIA, GUIDANCE, SYSTEM, CALL, ASSISTANT};

constexpr Lease LEASE_NONE = system_android_auto_ProjectionLease_ProjectionLease_PROJECTION_LEASE_NONE;
constexpr Lease ASKED = system_android_auto_ProjectionLease_ProjectionLease_PROJECTION_ASKED;
constexpr Lease GRANTED = system_android_auto_ProjectionLease_ProjectionLease_PROJECTION_GRANTED;
constexpr Lease DUCKED = system_android_auto_ProjectionLease_ProjectionLease_PROJECTION_DUCKED;
constexpr Lease LOST = system_android_auto_ProjectionLease_ProjectionLease_PROJECTION_LOST;

constexpr uint32_t kVersion = 1;   // of BRIDGE.md

// A text into a fixed field, cut at a character's edge (UTF-8) where it is too long
template <size_t N> void fit(char (&to)[N], const std::string& from) {
    size_t n = from.size() < N - 1 ? from.size() : N - 1;
    while (n > 0 && n < from.size() && (static_cast<unsigned char>(from[n]) & 0xC0) == 0x80) --n;
    std::memcpy(to, from.data(), n);
    to[n] = '\0';
}

// The pane is the room the shell grants, in its own pixels: 910x338 under the top bar on a 1280x400 screen, larger on a
// larger one. Its class decides what the phone may show (AA-T01), never an exact size: that drifted from the shell twice.
bool sane(uint32_t width, uint32_t height) { return width >= 64 && height >= 64 && width <= 4096 && height <= 4096; }

bool pane_fits(Shown shown, uint32_t width, uint32_t height) {   // §6.1: the shell's grant for a face, and the card
    switch (shown) {
        case CARD: return true;
        case SIMPLE: return sane(width, height);
        case FULL: return sane(width, height);
        default: return false;
    }
}

}  // namespace

Session::Session(Log log) : log_(std::move(log)) {
    state_.phase = IDLE;
    state_.driving = true;   // unknown counts as driving (§6.7)
    clear();
}

// ---- words ---------------------------------------------------------------------------------------------------------

const char* Session::word(Phase p) {
    switch (p) {
        case IDLE: return "idle";
        case ATTACHED: return "attached";
        case NEGOTIATING: return "negotiating";
        case READY: return "ready";
        case PRESENTING: return "presenting";
        case RELEASING: return "releasing";
        case FAILED: return "failed";
        case DISCONNECTED: return "disconnected";
        default: return "unknown";
    }
}
const char* Session::word(Problem p) {
    switch (p) {
        case NO_PROBLEM: return "none";
        case NO_CREDENTIAL: return "no_credential";
        case ENGINE: return "engine";
        case HANDSHAKE: return "handshake";
        case SIZE: return "size";
        case TRANSPORT: return "transport";
        default: return "unknown";
    }
}
const char* Session::word(Shown s) {
    switch (s) {
        case CARD: return "card";
        case SIMPLE: return "simple";
        case FULL: return "full";
        default: return "none";
    }
}
const char* Session::word(Role r) {
    switch (r) {
        case MEDIA: return "media";
        case GUIDANCE: return "guidance";
        case SYSTEM: return "system";
        case CALL: return "call";
        case ASSISTANT: return "assistant";
        default: return "unknown";
    }
}
const char* Session::word(Lease l) {
    switch (l) {
        case ASKED: return "asked";
        case GRANTED: return "granted";
        case DUCKED: return "ducked";
        case LOST: return "lost";
        default: return "none";
    }
}

// ---- the state -----------------------------------------------------------------------------------------------------

bool Session::in_session() const { return state_.phase == READY || state_.phase == PRESENTING; }
bool Session::linked() const { return state_.phase >= ATTACHED && state_.phase <= PRESENTING; }

void Session::phase(Phase p, Problem why) {
    if (state_.phase == p && state_.problem == why) return;
    say(std::string("phase ") + word(state_.phase) + " -> " + word(p) + (why != NO_PROBLEM ? std::string(" (") + word(why) + ")" : ""));
    state_.phase = p;
    state_.problem = why;
    if (p == IDLE) state_.transport = NO_TRANSPORT;
    changed_ = true;
}

void Session::give_back(bool system_too) {
    for (const Role r : kRoles) {
        if (r == SYSTEM && !system_too) continue;
        if (lease_of(r) != LEASE_NONE || pending_.count(r)) ask(AudioAsk::Kind::Release, r);
    }
}

void Session::clear() {
    give_back(true);   // every lease is given back now, not when the bridge or the audio service confirms (PRJ-T03)
    state_.shown = NONE;
    state_.width = 0;
    state_.height = 0;
    state_.phone[0] = '\0';
    state_.roles_count = 5;
    for (size_t i = 0; i < 5; ++i) state_.roles[i] = {kRoles[i], LEASE_NONE};
    state_.nav_projected = false;
    state_.calling = false;
    state_.has_now_playing = true;
    state_.now_playing = {};
    state_.has_next_turn = true;
    state_.next_turn = {};
    pending_.clear();
    again_.clear();
    held_.clear();   // a request held for a session that did not come: the engine's own default answers it
    changed_ = true;
}

Lease Session::lease_of(Role r) const {
    for (size_t i = 0; i < state_.roles_count; ++i) if (state_.roles[i].role == r) return state_.roles[i].lease;
    return LEASE_NONE;
}

void Session::set_lease(Role r, Lease l) {
    for (size_t i = 0; i < state_.roles_count; ++i) {
        if (state_.roles[i].role != r || state_.roles[i].lease == l) continue;
        say(std::string("lease ") + word(r) + " " + word(state_.roles[i].lease) + " -> " + word(l));
        state_.roles[i].lease = l;
        changed_ = true;
    }
}

std::vector<std::string> Session::take_commands() {
    std::vector<std::string> out;
    out.swap(commands_);
    return out;
}

std::vector<AudioAsk> Session::take_audio() {
    std::vector<AudioAsk> out;
    out.swap(audio_);
    return out;
}

bool Session::take_changed() {
    const bool was = changed_;
    changed_ = false;
    return was;
}

void Session::send(json::Object command) {
    if (connected_) commands_.push_back(command.dump());
}

void Session::reply_audio(uint32_t id, const char* state) {
    send(json::Object().set("command", "focus_reply").set("id", id).set("state", state));
}

void Session::reply_nav(uint32_t id, bool projected) {
    send(json::Object().set("command", "focus_reply").set("id", id).set("focus", projected ? "NAV_FOCUS_PROJECTED" : "NAV_FOCUS_NATIVE"));
}

// ---- the bridge ----------------------------------------------------------------------------------------------------

void Session::connected() {
    connected_ = true;
    hello_ok_ = false;
    commands_.clear();
    send(json::Object().set("command", "hello").set("version", kVersion));
    send(json::Object().set("command", "car").set("driving", bool(state_.driving)).set("night", night_));
    say("bridge connected");
}

void Session::leave() {
    back_by_.reset();
    if (state_.connection == 0) return;
    say("the phone's connection " + std::to_string(state_.connection) + " is over");
    state_.connection = 0;
    changed_ = true;
}

void Session::gone(Clock::time_point now) {
    if (!connected_) return;
    if (state_.connection != 0) back_by_ = now + kEngineBack;
    connected_ = false;
    hello_ok_ = false;
    commands_.clear();
    say("bridge gone");
    if (state_.phase == RELEASING) phase(IDLE);   // the person had ended it
    else if (linked()) phase(FAILED, ENGINE);     // the engine went with it; its grants are revoked (§3, AUD-T28)
    else return;
    clear();
}

void Session::event(const json::Object& e, Clock::time_point now) {
    const std::string name = e.text("event");
    if (name == "hello") {
        hello_ok_ = e.number("version") == kVersion;
        if (!hello_ok_) say("bridge speaks another version: its messages are not read");
        // Theia started the engine again: whatever failed with the last one is over, a missing key too (a car that has
        // just got its key starts the bridge again, the phone still plugged in); the new engine says its own
        else if (state_.phase == FAILED) phase(IDLE);
        // Nor does a new bridge know of the person's Disconnect: it takes the phone as it finds it
        else if (state_.phase == DISCONNECTED) phase(IDLE);
        return;
    }
    if (!hello_ok_) {
        say("bridge message before its hello: dropped");
        return;
    }
    if (name == "attached") {
        const std::string t = e.text("transport");
        if (t != "usb" && t != "wifi") { say("attached with an unknown transport: dropped"); return; }
        // ATTACHED already: the person's Connect, which the bridge confirms
        if (state_.phase != IDLE && state_.phase != ATTACHED) { say(std::string("attached in ") + word(state_.phase) + ": dropped"); return; }
        state_.transport = t == "usb" ? USB : WIFI;
        back_by_.reset();   // the phone is there, whichever engine says it
        phase(ATTACHED);
        return;
    }
    if (name == "negotiating") {
        if (state_.phase == ATTACHED) phase(NEGOTIATING);
        else say(std::string("negotiating in ") + word(state_.phase) + ": dropped");
        return;
    }
    if (name == "session") {
        if (state_.phase != ATTACHED && state_.phase != NEGOTIATING) { say(std::string("session in ") + word(state_.phase) + ": dropped"); return; }
        const auto w = e.number("width"), h = e.number("height");
        if (!w || !h || *w == 0 || *h == 0) { say("session without its size: dropped"); return; }
        ++state_.generation;
        // The connection is the phone on its cable, not the session: what ends and starts again on it is the same one
        if (state_.connection == 0) state_.connection = ++connections_;
        fit(state_.phone, e.text("phone"));
        state_.width = *w;
        state_.height = *h;
        say("session " + std::to_string(state_.generation) + " at " + std::to_string(*w) + "x" + std::to_string(*h));
        phase(READY);
        // The phone's own short sounds play under System for the whole session: its lease is ours, asked now; no
        // engine waits for its answer
        pending_[SYSTEM] = {0, "", Clock::time_point::max()};
        set_lease(SYSTEM, ASKED);
        ask(AudioAsk::Kind::Request, SYSTEM);
        // What the phone asked before the session was ready, answered now, within the time it had (S08)
        std::vector<Held> held;
        held.swap(held_);
        for (const auto& h : held) {
            if (h.until > now) answer(h.id, h.kind, h.request, h.until);
            else say("a focus request held past its time: the engine's default answered it");
        }
        return;
    }
    if (name == "focus") {
        focus(e, now);
        return;
    }
    if (name == "now_playing" || name == "next_turn" || name == "calling") {
        if (!in_session()) return;   // a status of no session
        if (name == "now_playing") {
            fit(state_.now_playing.title, e.text("title"));
            fit(state_.now_playing.artist, e.text("artist"));
            state_.now_playing.playing = e.flag("playing").value_or(false);
        } else if (name == "next_turn") {
            state_.next_turn.guiding = e.flag("guiding").value_or(false);
            fit(state_.next_turn.road, e.text("road"));
            state_.next_turn.distance_m = e.number("distance_m").value_or(0);
            state_.next_turn.turn = e.number("turn").value_or(0);
        } else {
            const bool on = e.flag("on").value_or(false);
            if (on != state_.calling) say(on ? "the phone reports a call" : "the phone reports no call");
            state_.calling = on;   // nothing is hung up when it ends here, nor when the session ends during it (§6.6)
        }
        changed_ = true;
        return;
    }
    if (name == "ended") {
        const std::string why = e.text("why");
        if (why == "person") phase(DISCONNECTED);   // the person's End: the phone is still there, Connect starts it again
        else if (why == "phone") phase(IDLE);
        else if (why == "no_credential") phase(FAILED, NO_CREDENTIAL);
        else if (why == "handshake") phase(FAILED, HANDSHAKE);
        else if (why == "size") phase(FAILED, SIZE);
        else if (why == "transport") phase(FAILED, TRANSPORT);
        else phase(FAILED, ENGINE);
        clear();
        return;
    }
    if (name == "detached") {   // the phone is gone: a failure is over too
        leave();
        phase(IDLE);
        clear();
        return;
    }
    say("bridge message of no known kind: dropped");
}

Role Session::role_for(const std::string& request) const {
    if (request == "AUDIO_FOCUS_GAIN") return MEDIA;
    if (request == "AUDIO_FOCUS_GAIN_TRANSIENT") return state_.calling ? CALL : ASSISTANT;
    if (request == "AUDIO_FOCUS_GAIN_TRANSIENT_MAY_DUCK") return GUIDANCE;
    return system_android_auto_ProjectionRole_ProjectionRole_PROJECTION_ROLE_UNKNOWN;
}

void Session::focus(const json::Object& e, Clock::time_point now) {
    const auto id = e.number("id");
    if (!id) { say("focus request without its id: dropped"); return; }   // nothing to answer to: the engine's default
    const std::string kind = e.text("kind"), request = e.text("request");
    // Before the session is ready (the phone asks its focus as it connects: a media app that resumes, S08): held, and
    // answered as the session comes, within the 450 ms it has from now. No session by then: the engine's default.
    if ((state_.phase == ATTACHED || state_.phase == NEGOTIATING) && (kind == "audio" || kind == "nav")) {
        say("focus request before the session: held");
        held_.push_back({*id, kind, request, now + kFocusWait});
        return;
    }
    answer(*id, kind, request, now + kFocusWait);
}

void Session::answer(uint32_t id, const std::string& kind, const std::string& request, Clock::time_point until) {
    if (kind == "nav") {
        // The phone guides only with the projected focus, and never while native navigation guides (AA-T03)
        const bool projected = in_session() && request == "NAV_FOCUS_PROJECTED" && !native_;
        reply_nav(id, projected);
        if (state_.nav_projected != projected) {
            state_.nav_projected = projected;
            changed_ = true;
            say(projected ? "navigation's focus to the phone" : "navigation's focus native");
        }
        return;
    }
    if (kind != "audio" || !in_session()) { reply_audio(id, "AUDIO_FOCUS_STATE_LOSS"); return; }
    if (request == "AUDIO_FOCUS_RELEASE") {   // the phone gives back all it holds; System is the session's, not its focus
        give_back(false);
        for (const Role r : kRoles) {
            if (r == SYSTEM) continue;
            set_lease(r, LEASE_NONE);
            pending_.erase(r);
            again_.erase(r);
        }
        reply_audio(id, "AUDIO_FOCUS_STATE_LOSS");
        return;
    }
    const Role r = role_for(request);
    if (r == system_android_auto_ProjectionRole_ProjectionRole_PROJECTION_ROLE_UNKNOWN) {
        say("focus request of no known kind: answered loss");
        reply_audio(id, "AUDIO_FOCUS_STATE_LOSS");
        return;
    }
    // Answered from the lease (§6.4): the audio service's answer comes as Lease. A request of the same role before it
    // takes the older one's place; the older one gets the engine's own default.
    if (pending_.count(r)) say(std::string("focus request for ") + word(r) + " in place of an unanswered one");
    pending_[r] = {id, request, until};
    set_lease(r, ASKED);
    ask(AudioAsk::Kind::Request, r, request == "AUDIO_FOCUS_GAIN_TRANSIENT_MAY_DUCK" ? AudioAsk::Mode::MayDuck : AudioAsk::Mode::Gain);
}

void Session::tick(Clock::time_point now) {
    if (back_by_ && *back_by_ <= now) leave();
    for (auto h = held_.begin(); h != held_.end();) {
        if (h->until > now) { ++h; continue; }
        say("a focus request held past its time: the engine's default answers it");
        h = held_.erase(h);
    }
    for (auto i = pending_.begin(); i != pending_.end();) {
        if (i->second.until > now) { ++i; continue; }
        say(std::string("no lease answer for ") + word(i->first) + " in time: the engine answers loss");
        const Role r = i->first;
        i = pending_.erase(i);
        set_lease(r, LEASE_NONE);
        ask(AudioAsk::Kind::Release, r);   // a grant now would be of a focus the phone has been refused
    }
}

// ---- the operations ------------------------------------------------------------------------------------------------

Said Session::show(Shown shown, uint32_t width, uint32_t height) {
    if (shown != CARD && shown != SIMPLE && shown != FULL) return Said::Invalid;   // Withdraw takes the screen back
    if (!pane_fits(shown, width, height)) {   // said, so that a refused grant is never a silent black pane
        say(std::string("show ") + word(shown) + " refused: " + std::to_string(width) + "x" + std::to_string(height) + " is no pane");
        return Said::Invalid;
    }
    if (!in_session()) return Said::Refused;
    // A step of the pane is a grant of another size: the session goes on, with its generation (PRJ-T02)
    say(std::string("shown ") + word(shown) + (shown == CARD ? "" : " at " + std::to_string(width) + "x" + std::to_string(height)));
    if (state_.shown != shown) changed_ = true;
    state_.shown = shown;
    phase(PRESENTING);
    // The phone's picture goes to the view with FULL alone: never on the card nor the simple face (AA-T01, PRJ-T01)
    send(json::Object().set("command", "present").set("generation", state_.generation).set("shown", word(shown))
             .set("frames", shown == FULL).set("width", shown == CARD ? 0u : width).set("height", shown == CARD ? 0u : height));
    return Said::Ok;
}

Said Session::withdraw() {
    if (state_.phase != PRESENTING) return Said::Refused;
    state_.shown = NONE;
    phase(READY);
    send(json::Object().set("command", "withdraw").set("generation", state_.generation));
    return Said::Ok;
}

Said Session::end() {
    if (!linked()) return Said::Refused;
    // A session's end names its generation (CON-T08); before the session there is none: the start the bridge is making
    if (in_session()) send(json::Object().set("command", "end").set("generation", state_.generation));
    else send(json::Object().set("command", "end"));
    phase(RELEASING);
    clear();   // its grants are given back now, not when the bridge confirms (PRJ-T03)
    return Said::Ok;
}

Said Session::connect() {
    // After the person's End, or when the bridge gave up taking the phone again (failed(transport)): the phone is still
    // plugged in, and the person asks for it again. The bridge confirms with attached, or says detached.
    const bool after_end = state_.phase == DISCONNECTED;
    const bool given_up = state_.phase == FAILED && state_.problem == TRANSPORT;
    if (!connected_ || !hello_ok_ || (!after_end && !given_up)) return Said::Refused;
    send(json::Object().set("command", "connect"));
    phase(ATTACHED);
    return Said::Ok;
}

Said Session::media(bool play) {
    if (!in_session()) return Said::Refused;
    send(json::Object().set("command", "media").set("generation", state_.generation).set("play", play));
    return Said::Ok;
}

Said Session::lease(Role role, Lease lease) {
    bool known = false;
    for (const Role r : kRoles) known = known || r == role;
    if (!known || (lease != GRANTED && lease != DUCKED && lease != LOST)) return Said::Invalid;
    if (!in_session()) return Said::Refused;
    const auto p = pending_.find(role);
    if (p != pending_.end()) {
        // The phone plays at full level and never ducks itself: ducking is the audio service's alone (§6.4, AUD-T30).
        // So a ducked grant is a grant to the phone.
        const char* state = lease == LOST ? "AUDIO_FOCUS_STATE_LOSS"
                            : p->second.request == "AUDIO_FOCUS_GAIN" ? "AUDIO_FOCUS_STATE_GAIN" : "AUDIO_FOCUS_STATE_GAIN_TRANSIENT";
        if (p->second.id != 0) reply_audio(p->second.id, state);   // System's is ours: no engine waits
        pending_.erase(p);
    } else if (lease_of(role) == LEASE_NONE || lease_of(role) == ASKED) {
        return Said::Refused;   // nothing asked nor held: an answer too late, the engine has answered loss
    }
    // Held, then lost for a while (another source paused it) and restored: the audio service's word again
    set_lease(role, lease);
    // The bridge plays each role's stream by its lease: a lost lease is silence at once (PRJ-T03)
    send(json::Object().set("command", "lease").set("generation", state_.generation).set("role", word(role)).set("lease", word(lease)));
    return Said::Ok;
}

void Session::audio_gone() {
    // What it granted is no more, and nobody is left to tell its streams apart: each held role is silent at once. An
    // unanswered request is left to the engine's own default. The phone was told GAIN and is not told otherwise (the
    // engine takes no focus word of ours but an answer to its request): what it holds, and System's lease for the
    // session, are asked again when the service is back (audio_back), and the session goes on.
    for (const Role r : kRoles) {
        const Lease l = lease_of(r);
        if (in_session() && (l == GRANTED || l == DUCKED || (r == SYSTEM && l == ASKED)))
            again_[r] = r == GUIDANCE ? AudioAsk::Mode::MayDuck : AudioAsk::Mode::Gain;
    }
    for (const Role r : kRoles) {
        if (pending_.erase(r)) set_lease(r, LEASE_NONE);
        else if (lease_of(r) == GRANTED || lease_of(r) == DUCKED) lease(r, LOST);
    }
    audio_.clear();
}

bool Session::audio_wanted() const { return in_session() && !again_.empty(); }

void Session::audio_back() {
    std::map<Role, AudioAsk::Mode> again;
    again.swap(again_);
    if (!in_session()) return;
    for (const auto& [r, mode] : again) {
        if (pending_.count(r)) continue;   // the phone has asked it anew meanwhile
        say(std::string("the audio service is back: ") + word(r) + " asked again");
        pending_[r] = {0, "", Clock::time_point::max()};   // no engine waits: the phone holds its focus already
        set_lease(r, ASKED);
        ask(AudioAsk::Kind::Request, r, mode);
    }
}

Said Session::native_guidance(bool on) {
    if (native_ != on) say(on ? "native navigation guides" : "native navigation stopped");
    native_ = on;
    if (on && state_.nav_projected) {
        // The last started wins. The phone keeps its route (we cannot stop it); its next request for the focus is refused
        state_.nav_projected = false;
        changed_ = true;
    }
    return Said::Ok;
}

Said Session::car(bool driving, bool night) {
    if (state_.driving != driving) changed_ = true;
    state_.driving = driving;
    night_ = night;
    send(json::Object().set("command", "car").set("driving", driving).set("night", night));   // never a position (D2)
    return Said::Ok;
}

}  // namespace prj
