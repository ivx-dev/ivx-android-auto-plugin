// The manager's state as qml/ reads it, and the two things the view asks of the manager: End and Media. Apache-2.0.
//
// The first form only: the faces at 455, 910 and 1280 and the frame socket are IVX-PRJ-001's WP04. The view keeps nothing
// of the phone's: the label, what plays and the next turn are the manager's state, told at each change (§6.8).
#include "lib/AndroidAutoView.hh"
#include "lib/ivx_plugin_codecs.hh"

namespace system_android_auto {

namespace rt = ::theia::runtime;

namespace {

QString text(const char* s) { return QString::fromUtf8(s); }

QString word(ProjectionPhase p) {
    switch (p) {
        case PROJECTION_IDLE: return "idle";
        case PROJECTION_ATTACHED: return "attached";
        case PROJECTION_NEGOTIATING: return "negotiating";
        case PROJECTION_READY: return "ready";
        case PROJECTION_PRESENTING: return "presenting";
        case PROJECTION_RELEASING: return "releasing";
        case PROJECTION_FAILED: return "failed";
        default: return "";
    }
}
QString word(ProjectionProblem p) {
    switch (p) {
        case PROJECTION_NO_CREDENTIAL: return "no_credential";
        case PROJECTION_ENGINE: return "engine";
        case PROJECTION_HANDSHAKE: return "handshake";
        case PROJECTION_SIZE: return "size";
        case PROJECTION_TRANSPORT: return "transport";
        default: return "";
    }
}
QString word(ProjectionClass c) {
    switch (c) {
        case PROJECTION_CARD: return "card";
        case PROJECTION_SIMPLE: return "simple";
        case PROJECTION_FULL: return "full";
        default: return "";
    }
}
QString word(system_ivx_plugin::PluginReason r) {
    switch (r) {
        case system_ivx_plugin::PLUGIN_OK: return "ok";
        case system_ivx_plugin::PLUGIN_REFUSED: return "refused";
        case system_ivx_plugin::PLUGIN_INVALID: return "invalid";
        default: return "failed";
    }
}

template <class M> std::optional<QVariantMap> asked(AndroidAutoInView::Ref& plugin, const M& m, const AndroidAutoInView::Tell& tell) {
    const auto r = rt::call<ProjectionAnswer>(plugin, m, 0, 2000);
    if (r.tag != rt::CallTag::Reply) return std::nullopt;
    if (r.reply.has_state) tell(r.reply.state);
    return QVariantMap{{"done", r.reply.reason == system_ivx_plugin::PLUGIN_OK}, {"reason", word(r.reply.reason)}};
}

}  // namespace

std::optional<ProjectionState> AndroidAutoInView::read(Ref& plugin) {
    const auto r = rt::call<ProjectionState>(plugin, ProjectionNow{}, 0, 1000);
    if (r.tag != rt::CallTag::Reply) return std::nullopt;
    return r.reply;
}

QVariantMap AndroidAutoInView::map(const State& s) {
    const bool session = s.phase == PROJECTION_READY || s.phase == PROJECTION_PRESENTING;
    return {
        {"phase", word(s.phase)},
        {"problem", word(s.problem)},
        {"session", session},
        {"active", session || s.phase == PROJECTION_ATTACHED || s.phase == PROJECTION_NEGOTIATING},
        {"phone", text(s.phone)},
        {"shown", word(s.shown)},
        {"title", text(s.now_playing.title)},
        {"artist", text(s.now_playing.artist)},
        {"playing", s.now_playing.playing},
        {"guiding", s.next_turn.guiding},
        {"road", text(s.next_turn.road)},
        {"distance_m", s.next_turn.distance_m},
        {"calling", s.calling},
    };
}

std::optional<QVariantMap> AndroidAutoInView::act(Ref& plugin, const ivx::ViewCall& call, const Tell& tell) {
    if (call.operation == "end") return asked(plugin, ProjectionEnd{}, tell);
    if (call.operation == "media") {
        ProjectionMedia m{};
        m.play = call.arguments.value("play").toBool();
        return asked(plugin, m, tell);
    }
    return QVariantMap{{"done", false}, {"reason", "invalid"}, {"why", "no such operation"}};
}

void AndroidAutoView::init(AndroidAutoViewState& s) { s.view.init(*this); }
void AndroidAutoView::handle_cast(const ProjectionState& m, AndroidAutoViewState& s) { s.view.event(m); }
void AndroidAutoView::handle_info(const char* info, AndroidAutoViewState& s) { s.view.info(*this, info); }

}  // namespace system_android_auto
