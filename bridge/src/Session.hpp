// Copyright 2026 the IVX authors. GPL-3.0-or-later (ivx-android-auto-plugin, LICENSE).
//
// The bridge's rules, with no socket, transport, decoder or PipeWire in them: what the engine and the manager say
// becomes messages to the other side, and the few switches the data plane reads (frames, each role's stream, the
// microphone). ../apps/AndroidAutoPlugin/BRIDGE.md is the manager's side; ../engine/EVENTS.md the engine's.
//
// Privacy (IVX-PRJ-001 §6.8, AA-T05): the phone's label, its device id, titles, artists and roads pass through here to
// the manager and are never written to the log. The log has phases, sizes, counts and generations.
#pragma once

#include <array>
#include <chrono>
#include <map>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "Json.hpp"

namespace ivx::bridge {

using Clock = std::chrono::steady_clock;

// The connection's clock (README.md, "The connection's states"):
// a session that ends by itself, the phone still listed, is taken again after these, one after the other while each try
// fails; after the last one fails the bridge gives up until the phone is plugged in again or the person asks (Connect)
inline constexpr std::array<std::chrono::milliseconds, 3> kRetryAfter{std::chrono::seconds(1), std::chrono::seconds(3),
                                                                      std::chrono::seconds(10)};
inline constexpr std::chrono::seconds kAttemptWait{10};   // a try that gives no session in this long has failed
inline constexpr std::chrono::seconds kSessionHeld{60};   // a session that lasted this long starts the tries anew
// After the person's End the engine resets the phone's USB (disconnect_device): its entry goes and comes back within a
// few seconds. Within this time from the End, the entry's leaving is not an unplug; an absence still there at its end is.
inline constexpr std::chrono::seconds kEndGrace{5};
// A bridge that finds the phone already connected asks the engine for a fresh session (disconnect_device, then
// connect_device when the phone is listed again); the phone not back in this long is gone
inline constexpr std::chrono::seconds kFreshWait{10};

enum class Role { Media, Guidance, System, Call, Assistant };
constexpr std::array<Role, 5> kRoles{Role::Media, Role::Guidance, Role::System, Role::Call, Role::Assistant};
const char* word(Role r);
std::optional<Role> role_of(std::string_view w);

enum class ToEngine { Control, Sensor, FocusReply, Configuration, Key };
struct EngineMessage {
    ToEngine type;
    std::string body;
};

// What the engine's touch message carries (transport TouchEventPayload): normalised 0..1 of the picture, the engine scales
// it to the negotiated touch area, which is the picture's size (the video less its margins).
struct Touch {
    float x = 0, y = 0;
    uint32_t pointer = 0, action = 0;
};

struct Settings {
    uint32_t width = 800, height = 480;   // the video size asked of the engine, and its touch area
    uint32_t density = 140;
    // What the head unit declares it will not show, in all, half on each side (IVX-PRJ-001 §6.2): the phone lays out
    // inside the rest, and the view is told to show only that (FRAMES.md, crop)
    uint32_t width_margin = 0, height_margin = 0;
    // The touchscreen offered to the phone, and the units of a tap (IVX_AA_TOUCH, tried on the bench, 27 Dec):
    //   ui       the whole video's size, a tap in the picture's own pixels from its top left (upstream's: its engine
    //            took half the margin off a point of the whole video, 0.1.2's; the default since 0.1.7)
    //   video    the whole video's size, a tap where it is in the whole video, margins included (0.1.3, 0.1.5, 0.1.6)
    //   picture  the picture's size, a tap in its pixels (0.1.4)
    enum class TouchArea { Ui, Video, Picture } touch = TouchArea::Ui;
    static std::optional<TouchArea> touch_area(const std::string& word);
    uint32_t touch_width() const { return touch == TouchArea::Picture ? width - width_margin : width; }
    uint32_t touch_height() const { return touch == TouchArea::Picture ? height - height_margin : height; }
    static bool size_known(uint32_t w, uint32_t h);   // one of the phone's codec resolutions the bridge offers
    bool margins_fit() const { return width_margin % 2 == 0 && height_margin % 2 == 0 && width_margin < width && height_margin < height; }
};

// The configuration the engine asks its frontend for (ServiceConfig JSON): the channels IVX offers the phone. No
// location sensor (D2): driving status and night mode only.
std::string configuration(const Settings& s);

class Session {
public:
    static constexpr int64_t kVersion = 1;

    explicit Session(Settings s) : settings_(s) {}

    // the clock: the program's loop at each turn, a test's own; what is due (a try, a wait's end) is done here
    void tick(Clock::time_point now);

    // the manager, on the control socket
    void manager_connected();
    void manager_gone();
    void manager_packet(std::string_view packet);

    // the engine, on the transport
    void engine_configuration_requested();
    void engine_control(std::string_view body);
    void engine_focus_request(std::string_view body);
    void engine_status(std::string_view body);
    void engine_lost();

    // the view, on the frame socket: a touch to send on, or none
    std::optional<Touch> view_touch(std::string_view packet);

    // drained by the program
    std::vector<std::string> take_to_manager();
    std::vector<EngineMessage> take_to_engine();
    std::vector<std::string> take_log();

    // what the data plane reads
    uint32_t generation() const { return generation_; }
    bool frames_on() const { return frames_ && generation_ != 0 && phase_ == Phase::Session; }
    bool role_open(Role r) const { return phase_ == Phase::Session && generation_ != 0 && lease_[index(r)]; }
    bool microphone_open() const { return role_open(Role::Call) || role_open(Role::Assistant); }
    bool in_session() const { return phase_ == Phase::Session; }
    bool lost() const { return lost_; }
    bool credential_missing() const { return credential_missing_; }
    uint32_t view_width() const { return view_w_; }
    uint32_t view_height() const { return view_h_; }
    const std::map<Role, std::string>& tokens() const { return tokens_; }   // the audio service's, per role, when given
    uint64_t touches_dropped() const { return touches_dropped_; }
    uint64_t commands_dropped() const { return commands_dropped_; }
    // The phone's media stream plays on the assistant's role while the assistant holds the sound and media does not
    // (the phone's voice answers come as media audio under a transient focus).
    Role media_audio_role() const { return lease_[index(Role::Assistant)] && !lease_[index(Role::Media)] ? Role::Assistant : Role::Media; }

private:
    enum class Phase { Idle, Attached, Session, Declined, Refused };
    enum class Why { None, NoCredential, Tries };   // why Refused
    static size_t index(Role r) { return static_cast<size_t>(r); }
    static const char* word(Phase p);

    void to_manager(const json::Writer& w);
    void to_engine(ToEngine t, std::string body) { engine_.push_back({t, std::move(body)}); }
    void log(std::string line) { log_.push_back(std::move(line)); }
    void phase(Phase p);
    void devices(const json::Value& list);
    void take(const json::Value& d);                  // a phone found in Idle: attached, and a session asked
    void connect_now();                               // connect_device for the phone, a try's clock started
    void try_again();                                 // the phone listed, not connected, and nobody asked so
    void give_up();
    void gone_away();                                 // the phone is gone: detached, Idle
    void to_session(const json::Value& d);
    void person_connect();
    void announce_session();
    void clear_session();
    bool adopt(const json::Value& command);
    void send_car();
    void status_media(const std::string& message, const std::string& text);
    void status_navigation(const std::string& message, const std::string& text);
    void status_phone(const std::string& message, const std::string& text);

    Settings settings_;
    Phase phase_ = Phase::Idle;
    bool connected_ = false, hello_ok_ = false, lost_ = false, credential_missing_ = false;
    std::string device_, transport_, label_;   // the phone: never logged
    uint32_t generation_ = 0, last_generation_ = 0;
    bool frames_ = false;
    uint32_t view_w_ = 0, view_h_ = 0;
    std::array<bool, 5> lease_{};
    std::map<Role, std::string> tokens_;
    std::optional<bool> driving_, night_;
    uint64_t touches_dropped_ = 0, commands_dropped_ = 0;

    Clock::time_point now_{};
    Why why_ = Why::None;
    bool heard_list_ = false;     // a device list heard from this engine: a connected phone in the first one is from before
    bool listed_ = false;         // the phone (device_) is in the last list
    size_t tries_ = 0;            // tries made since the last session that held, or the last plug or Connect
    std::optional<Clock::time_point> try_at_;      // connect_device due then (Attached)
    std::optional<Clock::time_point> try_until_;   // the try under way fails then (Attached)
    bool connecting_ = false;     // the engine said `connecting` for the try under way
    Clock::time_point session_since_{};
    Clock::time_point declined_at_{};
    bool absent_ = false;         // Declined: the phone's entry is gone, and the grace not over
    bool reset_seen_ = false;     // Declined: the entry has gone since the End (the engine's reset, or an unplug)
    std::optional<Clock::time_point> fresh_until_;   // Attached: disconnect_device sent for a fresh session, the phone not back yet

    struct {
        std::string title, artist;
        bool playing = false;
    } media_;
    struct {
        bool guiding = false;
        std::string road;
        int64_t distance_m = 0, turn = 0;
    } nav_;
    bool calling_ = false;

    std::vector<std::string> manager_;
    std::vector<EngineMessage> engine_;
    std::vector<std::string> log_;
};

}  // namespace ivx::bridge
