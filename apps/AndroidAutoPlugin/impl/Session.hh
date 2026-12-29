// The manager's rules (IVX-PRJ-001 §4 and §6): one projection session as the bridge tells it, what L8 grants through the
// shell, what the audio service answers, and what the bridge is told to do. No socket, no clock of its own and no Theia
// here: the node (AndroidAutoPlugin_handlers.cc) and the bridge's socket (Bridge.cc) feed it, and the tests drive it
// alone. Apache-2.0, our own: it links nothing of the engine's.
//
// Nothing of the phone's content goes into a log line from here: no label, no title, no road (§6.8). The log has phases,
// reasons, sizes and counts.
#pragma once

#include "impl/Json.hh"
#include "system/android_auto/android_auto.pb.h"

#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace prj {

using Clock = std::chrono::steady_clock;
using State = system_android_auto_ProjectionState;
using Phase = system_android_auto_ProjectionPhase;
using Problem = system_android_auto_ProjectionProblem;
using Shown = system_android_auto_ProjectionClass;
using Role = system_android_auto_ProjectionRole;
using Lease = system_android_auto_ProjectionLease;

// What an operation is answered (the model's PluginReason, without the dependency)
enum class Said { Ok, Invalid, Refused };

// What the audio service is to be asked (audiod's node port, the node's to carry out). A role's lease is asked when the
// phone asks its focus, and System's for the whole session; each is given back when the phone gives it back, when its
// answer came too late for the engine, and at the session's end and the engine's loss. The audio service's answer comes
// back as lease(); the manager ducks and pauses nothing by itself.
struct AudioAsk {
    enum class Kind { Request, Release } kind;
    Role role;
    enum class Mode { Gain, MayDuck } mode = Mode::Gain;   // Gain is renewed while held; MayDuck is a prompt's, 15 s at most
    bool operator==(const AudioAsk& o) const { return kind == o.kind && role == o.role && mode == o.mode; }
};

// How long a focus request of the phone waits for the audio service. The engine answers it LOSS by itself at 500 ms
// (engine/EVENTS.md, patch 0002): the manager gives up a little before, so that no answer of ours comes after the
// engine's own. A request that comes before the session is ready (ATTACHED, NEGOTIATING: the phone asks as it connects)
// is held and answered when the session comes, within the same 450 ms from its coming; else the engine's default stands.
inline constexpr std::chrono::milliseconds kFocusWait{450};

// The engine went, and a phone was there: Theia starts another (RestartSec 2 s), which finds the phone on the same cable and says
// attached. By then it must have, or the phone is taken to be gone.
inline constexpr std::chrono::seconds kEngineBack{20};

class Session {
public:
    using Log = std::function<void(const std::string&)>;   // states, reasons, sizes: never the phone's content
    explicit Session(Log log = {});

    // ---- the bridge ---------------------------------------------------------------------------------------------
    void connected();                                  // its socket is there: hello and the car's readings go out
    void gone(Clock::time_point now = Clock::now());   // its socket went away: the engine with it (§3: failed(engine))
    void event(const json::Object& e, Clock::time_point now);   // one message of the bridge (BRIDGE.md)
    void tick(Clock::time_point now);                  // focus requests the audio service did not answer in time

    // ---- the model's operations ---------------------------------------------------------------------------------
    Said show(Shown shown, uint32_t width, uint32_t height);   // L8's grant, through the shell
    Said withdraw();
    Said end();                                        // the person ends the session (or the start of one)
    Said connect();                                    // the person starts it again, the phone still plugged in
    Said media(bool play);                             // Nina's play and pause, the card's key
    Said lease(Role role, Lease lease);                // the audio service's answer (its node port, by the node)
    void audio_gone();                                 // the audio service went away: what it granted is no more
    bool audio_wanted() const;                         // ... and the phone still holds focus that needs it back
    void audio_back();                                 // it is there again: each such role asked anew, the session goes on
    Said native_guidance(bool on);
    Said car(bool driving, bool night);

    // ---- what the node reads ------------------------------------------------------------------------------------
    const State& state() const { return state_; }      // the stamp is the node's to fill
    std::vector<std::string> take_commands();          // to the bridge, in order (BRIDGE.md)
    std::vector<AudioAsk> take_audio();                // to the audio service, in order
    bool take_changed();                               // the state changed since the last call

    // Words for the log and for the bridge
    static const char* word(Phase p);
    static const char* word(Problem p);
    static const char* word(Shown s);
    static const char* word(Role r);
    static const char* word(Lease l);

private:
    struct Pending {           // a focus request of the phone, waiting for the audio service
        uint32_t id;           // 0: ours (System's lease for the session), no engine waits for it
        std::string request;   // AUDIO_FOCUS_GAIN, AUDIO_FOCUS_GAIN_TRANSIENT or AUDIO_FOCUS_GAIN_TRANSIENT_MAY_DUCK
        Clock::time_point until;
    };

    struct Held {              // a focus request that came before the session was ready (ATTACHED, NEGOTIATING)
        uint32_t id;
        std::string kind, request;
        Clock::time_point until;   // its 450 ms, from when it came: past it, the engine's default is the answer
    };

    bool in_session() const;   // READY or PRESENTING: the phone talks
    bool linked() const;       // ATTACHED to PRESENTING: there is something to end
    void phase(Phase p, Problem why = system_android_auto_ProjectionProblem_ProjectionProblem_PROJECTION_NO_PROBLEM);
    void leave();              // the phone is no longer there: its connection is over
    void clear();              // what the session had: its grants, its contents, its label
    void send(json::Object command);
    void reply_audio(uint32_t id, const char* state);
    void reply_nav(uint32_t id, bool projected);
    void focus(const json::Object& e, Clock::time_point now);
    void answer(uint32_t id, const std::string& kind, const std::string& request, Clock::time_point until);
    void set_lease(Role r, Lease l);
    Lease lease_of(Role r) const;
    Role role_for(const std::string& request) const;
    void say(const std::string& line) const { if (log_) log_(line); }
    void ask(AudioAsk::Kind kind, Role role, AudioAsk::Mode mode = AudioAsk::Mode::Gain) { audio_.push_back({kind, role, mode}); }
    void give_back(bool system_too);   // every lease held or asked, to the audio service

    Log log_;
    State state_{};
    bool connected_ = false;
    bool hello_ok_ = false;        // the bridge said hello with our version
    bool native_ = false;          // native navigation guides
    bool night_ = false;
    bool changed_ = true;
    uint32_t connections_ = 0;     // since the start of this process
    std::optional<Clock::time_point> back_by_;   // the engine went under a phone: when it must have it again
    std::map<Role, Pending> pending_;
    std::vector<Held> held_;       // in the order they came
    std::map<Role, AudioAsk::Mode> again_;   // granted when the audio service went: asked again when it is back
    std::vector<std::string> commands_;
    std::vector<AudioAsk> audio_;
};

}  // namespace prj
