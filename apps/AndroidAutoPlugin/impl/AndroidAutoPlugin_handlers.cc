// The manager's handlers (system.android_auto, ivx-prj-manager): the model's operations answered from impl/Session, and
// the bridge's socket (impl/Bridge) fed into it. Apache-2.0: Theia, a socket and our own messages; nothing of the
// engine's is linked (PRJ-T09).
#include "lib/AndroidAutoPlugin.hh"

#include "lib/ivx_plugin_codecs.hh"
#include "ParamsConfig.hh"

#include <string>

namespace system_android_auto {
namespace {

using system_ivx_plugin::PluginReason;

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

// What the session has for the bridge goes out; a change of the state is told
void flush(AndroidAutoPlugin& node, AndroidAutoPluginState& s) {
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
                                                     ivx::plugin::Identity{tipc_instance(), "android-auto", s.start, "0.1.0", ""});
}

void AndroidAutoPlugin::handle_info(const char* info, AndroidAutoPluginState& s) {
    const std::string i = info;
    if (i == "listeners") {
        broadcast_events_projection_state(whole(s));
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
                if (item.link == s.link) s.session->gone();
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

ProjectionAnswer AndroidAutoPlugin::handle_call(const ProjectionMedia& m, AndroidAutoPluginState& s) {
    ANSWERED(s.session->media(m.play));
}

ProjectionAnswer AndroidAutoPlugin::handle_call(const ProjectionLeaseAnswer& m, AndroidAutoPluginState& s) {
    ANSWERED(s.session->lease(m.role, m.lease));
}

ProjectionAnswer AndroidAutoPlugin::handle_call(const ProjectionNativeGuidance& m, AndroidAutoPluginState& s) {
    ANSWERED(s.session->native_guidance(m.on));
}

ProjectionAnswer AndroidAutoPlugin::handle_call(const ProjectionCar& m, AndroidAutoPluginState& s) {
    ANSWERED(s.session->car(m.driving, m.night));
}

#undef ANSWERED

}  // namespace system_android_auto
