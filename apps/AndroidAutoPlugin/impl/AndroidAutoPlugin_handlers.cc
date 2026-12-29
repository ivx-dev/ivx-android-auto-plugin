// The manager's handlers (system.android_auto, ivx-prj-manager): the model's operations answered from impl/Session, and
// the bridge's socket (impl/Bridge) fed into it. Apache-2.0: Theia, a socket and our own messages; nothing of the
// engine's is linked (PRJ-T09).
#include "lib/AndroidAutoPlugin.hh"

#include "lib/AndroidAutoPlugin_netgraph.hh"
#include "lib/ivx_plugin_codecs.hh"
#include "ParamsConfig.hh"
#include "TimerService.hh"

#include <algorithm>
#include <string>

// The audio service's words, without their package
#define FOCUS(kind, word) system_ivxaudio_Focus##kind##_Focus##kind##_FOCUS_##word

namespace system_android_auto {

// The audio service's node port (audiod/README.md, "The port for plugins that are nodes")
struct AudioClient { netgraph::AudioPortRef ref; };

namespace {

namespace rt = ::theia::runtime;
using system_ivx_plugin::PluginReason;

// Each call to the audio service is bounded, so that its answer can still reach the engine within the 450 ms the
// manager has (Session.hh); a grant comes as a decision, which may come before the answer.
constexpr int kReach = 100, kAnswer = 300;
constexpr int kRenewEvery = 10000;          // ms; a Gain lease not renewed ends after 30 s
constexpr uint32_t kPromptMs = 15000;       // a prompt's lease (MayDuck), the longest the service gives
constexpr int kAfterWait = 460;             // ms after a request: the session's clock, when no bridge message comes
constexpr int kAudioBackEvery = 1000;       // ms: the audio service looked for again, while the phone holds what it granted
constexpr const char* kPart = "android-auto";   // the system part in plugin.yaml

// The part's role for each of the phone's: its call and its assistant are both two-way voice, the part's Call
const char* part_role(prj::Role r) {
    switch (r) {
        case system_android_auto_ProjectionRole_ProjectionRole_PROJECTION_MEDIA: return "Music";
        case system_android_auto_ProjectionRole_ProjectionRole_PROJECTION_GUIDANCE: return "Navigation";
        case system_android_auto_ProjectionRole_ProjectionRole_PROJECTION_CALL:
        case system_android_auto_ProjectionRole_ProjectionRole_PROJECTION_ASSISTANT: return "Call";
        case system_android_auto_ProjectionRole_ProjectionRole_PROJECTION_SYSTEM: return "System";
        default: return nullptr;
    }
}

constexpr prj::Lease kGranted = system_android_auto_ProjectionLease_ProjectionLease_PROJECTION_GRANTED;
constexpr prj::Lease kDucked = system_android_auto_ProjectionLease_ProjectionLease_PROJECTION_DUCKED;
constexpr prj::Lease kLost = system_android_auto_ProjectionLease_ProjectionLease_PROJECTION_LOST;

template <size_t N> void put(char (&to)[N], const std::string& from) { to[from.copy(to, N - 1)] = '\0'; }

PluginReason reason(prj::Said s) {
    switch (s) {
        case prj::Said::Ok: return system_ivx_plugin::PLUGIN_OK;
        case prj::Said::Invalid: return system_ivx_plugin::PLUGIN_INVALID;
        case prj::Said::Refused: break;
    }
    return system_ivx_plugin::PLUGIN_REFUSED;
}

ProjectionState whole(const AndroidAutoPluginState& s) {
    ProjectionState m = s.session->state();
    m.has_stamp = true;
    put(m.stamp.start, s.start);
    m.stamp.revision = s.revision;
    return m;
}

// What the session asks of the audio service, carried out on the node port. Its answer to a request is the lease (or the
// refusal: the engine is answered loss); the grant itself comes as a decision (handle_cast).
void ask_audio(AndroidAutoPlugin& node, AndroidAutoPluginState& s) {
    for (const auto& a : s.session->take_audio()) {
        const char* name = part_role(a.role);
        if (!name) continue;
        if (a.kind == prj::AudioAsk::Kind::Release) {
            const auto h = s.held.find(name);
            if (h == s.held.end() || h->second.role != a.role) continue;   // not asked, or the part's Call is the other's now
            if (s.audio) {
                FocusRelease m{};
                m.plugin = node.tipc_instance();
                put(m.start, s.start);
                m.lease = h->second.lease;
                rt::call<FocusAnswer>(s.audio->ref, m, 0, kAnswer);
            }
            s.held.erase(h);
            continue;
        }
        if (!s.audio) {
            auto client = std::make_shared<AudioClient>();
            if (!client->ref.connect(kReach)) {
                node.log().warn(std::string("the audio service is not there: ") + name + " is not asked, the engine answers by itself");
                continue;
            }
            client->ref.monitor(node);
            s.audio = std::move(client);
        }
        FocusRequest m{};
        m.plugin = node.tipc_instance();
        put(m.start, s.start);
        put(m.service, kPart);
        put(m.role, name);
        const bool prompt = a.mode == prj::AudioAsk::Mode::MayDuck;
        m.mode = prompt ? FOCUS(Mode, GAIN_MAY_DUCK) : FOCUS(Mode, GAIN);
        m.duration_ms = prompt ? kPromptMs : 0;
        const auto r = rt::call<FocusAnswer>(s.audio->ref, m, 0, kAnswer);
        rt::process_timers().send_after(kAfterWait, node, "tick");
        if (r.tag != rt::CallTag::Reply || r.reply.reason == FOCUS(Reason, NO_ANSWER)) {
            node.log().warn(std::string("the audio service did not answer for ") + name + ": the engine answers by itself");
            continue;
        }
        if (r.reply.reason != FOCUS(Reason, OK) || r.reply.state == FOCUS(State, DENIED)) {
            node.log().info(std::string(name) + " refused by the audio service (" + std::to_string(int(r.reply.reason)) + ")");
            s.session->lease(a.role, kLost);
            continue;
        }
        s.held[name] = Held{r.reply.lease, a.role, !prompt};
    }
}

// What the session has for the audio service and the bridge goes out; a change of the state is told
void flush(AndroidAutoPlugin& node, AndroidAutoPluginState& s) {
    ask_audio(node, s);
    s.bridge->send(s.link, s.session->take_commands());
    if (s.session->take_changed()) {
        ++s.revision;
        node.broadcast_events_projection_state(whole(s));
        s.attach->changed(s.revision);
    }
}

}  // namespace

void AndroidAutoPlugin::init(AndroidAutoPluginState& s) {
    s.start = ivx::plugin::newStart();
    const auto params = ::theia::runtime::get_config().node(kNodeName);
    const std::string path = params.str("bridge", "/run/ivx-plugins/android-auto/bridge.sock");
    if (params.boolean("stand_in", false)) log().info("the bridge runs the stand-in engine (standin/): no phone");
    s.session = std::make_unique<prj::Session>([this](const std::string& line) { log().info(line); });
    pg_watch<ProjectionState>([this] { ::theia::runtime::post_info(*this, "listeners"); });
    s.bridge = std::make_unique<prj::Bridge>(path, [this] { ::theia::runtime::post_info(*this, "bridge"); });
    s.bridge->start();
    s.attach = std::make_unique<ivx::plugin::Attach>(ivx::plugin::Peer::Core,
                                                     ivx::plugin::Identity{tipc_instance(), "android-auto", s.start, "0.2.2", ""});
    rt::process_timers().send_after(kRenewEvery, *this, "renew");
}

void AndroidAutoPlugin::handle_info(const char* info, AndroidAutoPluginState& s) {
    const std::string i = info;
    if (i == "listeners") {
        broadcast_events_projection_state(whole(s));
        return;
    }
    if (i == "tick") {   // a request's time is over: the engine has answered by itself
        s.session->tick(prj::Clock::now());
        flush(*this, s);
        return;
    }
    if (i == "renew") {  // each Gain lease held, renewed; one the service no longer knows is lost
        for (auto h = s.held.begin(); s.audio && h != s.held.end();) {
            if (!h->second.renewed) { ++h; continue; }
            FocusRenew m{};
            m.plugin = tipc_instance();
            put(m.start, s.start);
            m.lease = h->second.lease;
            const auto r = rt::call<FocusAnswer>(s.audio->ref, m, 0, kAnswer);
            if (r.tag == rt::CallTag::Reply && (r.reply.reason == FOCUS(Reason, UNKNOWN_LEASE) || r.reply.reason == FOCUS(Reason, EXPIRED))) {
                s.session->lease(h->second.role, kLost);
                h = s.held.erase(h);
            } else {
                ++h;
            }
        }
        flush(*this, s);
        rt::process_timers().send_after(kRenewEvery, *this, "renew");
        return;
    }
    if (i.rfind("down:", 0) == 0) {   // the audio service went away: whoever comes next knows no lease of ours
        s.audio.reset();
        s.held.clear();
        s.decided = 0;
        s.session->audio_gone();
        flush(*this, s);
        if (s.session->audio_wanted()) rt::process_timers().send_after(kAudioBackEvery, *this, "audio_back");
        return;
    }
    if (i == "audio_back") {   // it restarts (with PipeWire, say): when it is there again, what the phone holds is asked anew
        if (!s.session->audio_wanted()) return;
        if (!s.audio) {
            auto client = std::make_shared<AudioClient>();
            if (!client->ref.connect(kReach)) {
                rt::process_timers().send_after(kAudioBackEvery, *this, "audio_back");
                return;
            }
            client->ref.monitor(*this);
            s.audio = std::move(client);
        }
        log().info("the audio service is back");
        s.session->audio_back();
        flush(*this, s);
        return;
    }
    if (i != "bridge") return;
    const auto now = prj::Clock::now();
    for (auto& item : s.bridge->take()) {
        switch (item.kind) {
            case prj::Bridge::Item::Kind::Up:
                s.link = item.link;
                s.session->connected();
                break;
            case prj::Bridge::Item::Kind::Down:
                if (item.link != s.link) break;
                s.session->gone(now);
                rt::process_timers().send_after(int(std::chrono::milliseconds(prj::kEngineBack).count()) + kAfterWait, *this, "tick");
                break;
            case prj::Bridge::Item::Kind::Message:
                if (item.link != s.link) break;   // an earlier connection's
                if (const auto e = prj::json::Object::parse(item.text)) s.session->event(*e, now);
                else log().warn("a bridge message that is not one flat JSON object: dropped");
                break;
        }
        flush(*this, s);   // commands of one connection go before the next one's Up
    }
    s.session->tick(now);
    flush(*this, s);
}

// The audio service's decision on one of the leases: the only word the engine is answered from (§6.4). The manager ducks
// and pauses nothing by itself: a duck or a pause comes from here, for the role it concerns.
void AndroidAutoPlugin::handle_cast(const FocusDecision& m, AndroidAutoPluginState& s) {
    if (m.revision < s.decided) return;   // an old one
    s.decided = m.revision;
    const auto h = std::find_if(s.held.begin(), s.held.end(), [&](const auto& e) { return e.second.lease == m.lease; });
    if (h == s.held.end()) return;        // given back already, or another start's
    const prj::Role role = h->second.role;
    prj::Lease l;
    switch (m.state) {
        case FOCUS(State, ACTIVE): l = m.notice == FOCUS(Notice, LOSS_CAN_DUCK) ? kDucked : kGranted; break;
        case FOCUS(State, SUSPENDED): l = kLost; break;   // silent for a while; it may be restored
        case FOCUS(State, REVOKED):
        case FOCUS(State, RELEASED):
        case FOCUS(State, DENIED): l = kLost; s.held.erase(h); break;
        default: return;                                  // pending or delayed: still asked
    }
    s.session->lease(role, l);
    flush(*this, s);
}

ProjectionState AndroidAutoPlugin::handle_call(const ProjectionNow&, AndroidAutoPluginState& s) { return whole(s); }

#define ANSWERED(said)                                     \
    do {                                                   \
        const prj::Said r_ = (said);                       \
        flush(*this, s);                                          \
        ProjectionAnswer out{};                            \
        out.reason = reason(r_);                           \
        out.has_state = true;                              \
        out.state = whole(s);                              \
        return out;                                        \
    } while (false)

ProjectionAnswer AndroidAutoPlugin::handle_call(const ProjectionShow& m, AndroidAutoPluginState& s) {
    ANSWERED(s.session->show(m.shown, m.width, m.height));
}

ProjectionAnswer AndroidAutoPlugin::handle_call(const ProjectionWithdraw&, AndroidAutoPluginState& s) {
    ANSWERED(s.session->withdraw());
}

ProjectionAnswer AndroidAutoPlugin::handle_call(const ProjectionEnd&, AndroidAutoPluginState& s) {
    ANSWERED(s.session->end());
}

ProjectionAnswer AndroidAutoPlugin::handle_call(const ProjectionConnect&, AndroidAutoPluginState& s) {
    ANSWERED(s.session->connect());
}

ProjectionAnswer AndroidAutoPlugin::handle_call(const ProjectionMedia& m, AndroidAutoPluginState& s) {
    ANSWERED(s.session->media(m.play));
}

ProjectionAnswer AndroidAutoPlugin::handle_call(const ProjectionNativeGuidance& m, AndroidAutoPluginState& s) {
    ANSWERED(s.session->native_guidance(m.on));
}

ProjectionAnswer AndroidAutoPlugin::handle_call(const ProjectionCar& m, AndroidAutoPluginState& s) {
    ANSWERED(s.session->car(m.driving, m.night));
}

#undef ANSWERED

}  // namespace system_android_auto
