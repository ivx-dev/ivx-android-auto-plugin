// The manager's state as qml/ reads it, and what the view asks of the manager: Show and Withdraw (the shell's grant, as L8's
// stand-in), End (the person's alone) and Media. Apache-2.0: the picture is the catalog's Projection, on the bridge's frame
// socket (bridge/FRAMES.md); nothing of the engine's or the bridge's is linked here.
//
// The view keeps nothing of the phone's: the label, what plays and the next turn are the manager's state, told at each
// change, and never logged (§6.8).
#include "lib/AndroidAutoView.hh"
#include "lib/ivx_plugin_codecs.hh"

#include <QCoreApplication>
#include <QLocale>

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
        case PROJECTION_DISCONNECTED: return "disconnected";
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

QString tr(const char* words) { return QCoreApplication::translate("AndroidAuto", words); }

// The bridge's frame socket; IVX_AA_FRAMES for a test's own
QString frames() {
    const auto given = qEnvironmentVariable("IVX_AA_FRAMES");
    return given.isEmpty() ? QStringLiteral("/run/ivx-plugins/android-auto/frames.sock") : given;
}

// What the open faces say while there is no picture: a line, and what to do
std::pair<QString, QString> said(const system_android_auto_ProjectionState& s) {
    switch (s.phase) {
        case PROJECTION_ATTACHED:
        case PROJECTION_NEGOTIATING: return {tr("Starting Android Auto"), tr("Your phone may ask you to allow it.")};
        case PROJECTION_READY:
        case PROJECTION_PRESENTING: return {tr("Waiting for the phone's screen"), ""};
        case PROJECTION_RELEASING: return {tr("Disconnecting"), ""};
        case PROJECTION_DISCONNECTED:
            return {tr("Disconnected"), tr("Your phone is still plugged in. Connect starts Android Auto again.")};
        case PROJECTION_FAILED:
            switch (s.problem) {
                case PROJECTION_NO_CREDENTIAL: return {tr("This car has no Android Auto key yet"), tr("Until it has one, no phone can connect.")};
                case PROJECTION_ENGINE: return {tr("Android Auto stopped"), tr("It starts again by itself.")};
                case PROJECTION_HANDSHAKE: return {tr("The phone refused the connection"), tr("Unplug it and plug it in again.")};
                case PROJECTION_SIZE: return {tr("The phone cannot show its screen here"), tr("It does not accept this screen's size.")};
                case PROJECTION_TRANSPORT: return {tr("The phone was disconnected"), tr("Check the cable, and plug it in again.")};
                default: return {tr("Android Auto is not working"), ""};
            }
        case PROJECTION_IDLE:   // the phone's own end of it, still on its cable
            if (s.connection) return {tr("Android Auto was ended on the phone"), tr("Your phone is still plugged in.")};
            [[fallthrough]];
        default: return {tr("Plug in your phone"), tr("Android Auto starts when your phone is connected by its cable.")};
    }
}

// The next turn in words, from the phone's own turn code (NavigationManeuver's type) and its distance and road
QString turn(uint32_t t) {
    if (t >= 13 && t <= 20) return t % 2 ? tr("Take the ramp on the left") : tr("Take the ramp on the right");
    if (t >= 21 && t <= 24) return t % 2 ? tr("Take the exit on the left") : tr("Take the exit on the right");
    if (t >= 32 && t <= 35) return tr("Go round the roundabout");
    switch (t) {
        case 1: return tr("Start");
        case 2: return tr("Continue");
        case 3: case 25: return tr("Keep left");
        case 4: case 26: return tr("Keep right");
        case 5: return tr("Turn slightly left");
        case 6: return tr("Turn slightly right");
        case 7: return tr("Turn left");
        case 8: return tr("Turn right");
        case 9: return tr("Turn sharp left");
        case 10: return tr("Turn sharp right");
        case 11: case 12: return tr("Make a U-turn");
        case 27: return tr("Merge left");
        case 28: return tr("Merge right");
        case 29: return tr("Merge");
        case 30: return tr("Enter the roundabout");
        case 31: return tr("Leave the roundabout");
        case 36: return tr("Go straight on");
        case 37: return tr("Take the ferry");
        case 38: return tr("Take the train");
        case 39: case 40: return tr("Arrive");
        case 41: return tr("Your destination is on the left");
        case 42: return tr("Your destination is on the right");
        default: return "";
    }
}
QString distance(uint32_t m) {
    if (m == 0) return "";
    if (m < 1000) return QString("%1 m").arg(m < 100 ? (m + 5) / 10 * 10 : (m + 25) / 50 * 50);
    return QString("%1 km").arg(QLocale::c().toString(m / 1000.0, 'f', m < 10000 ? 1 : 0));
}
QString next_words(const system_android_auto_ProjectionNextTurn& n) {
    if (!n.guiding) return "";
    QStringList parts;
    for (const auto& part : {distance(n.distance_m), turn(n.turn), text(n.road)})
        if (!part.isEmpty()) parts << part;
    return parts.join(" · ");
}

// The face shown last (its token), so that a face that goes when another has come does not take the screen back from it: a
// step of the pane, or the same face shown again, makes the new face (which says so at once, "face") before the old one
// goes, and a class would not tell two faces of the full class apart. The node's thread alone calls act().
QString shown_last;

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

// The person may ask for Android Auto again without unplugging: after their Disconnect, and when the phone was not taken
// back after it dropped (the manager's Connect)
static bool connectable(const system_android_auto_ProjectionState& s) {
    return s.phase == PROJECTION_DISCONNECTED || (s.phase == PROJECTION_FAILED && s.problem == PROJECTION_TRANSPORT);
}

QVariantMap AndroidAutoInView::map(const State& s) {
    const bool session = s.phase == PROJECTION_READY || s.phase == PROJECTION_PRESENTING;
    // For the shell (ivx-hmi ivi-core/README.md): the phone that is there now, whose screen comes up by itself once; and what
    // Settings offers a person to press
    QVariantMap offer;
    if (connectable(s)) offer = {{"call", "connect"}, {"name", tr("Connect")}};
    return {
        {"visit", s.connection},
        {"offer", offer},
        {"phase", word(s.phase)},
        {"problem", word(s.problem)},
        {"session", session},
        {"attached", session || s.phase == PROJECTION_ATTACHED || s.phase == PROJECTION_NEGOTIATING},   // not "active": IVI Core's (the stamp)
        {"connectable", connectable(s)},
        {"phone", text(s.phone)},
        {"shown", word(s.shown)},
        {"title", text(s.now_playing.title)},
        {"artist", text(s.now_playing.artist)},
        {"playing", s.now_playing.playing},
        {"guiding", s.next_turn.guiding},
        {"road", text(s.next_turn.road)},
        {"distance_m", s.next_turn.distance_m},
        {"calling", s.calling},
        {"generation", s.generation},
        {"width", s.width},
        {"height", s.height},
        {"turn", s.next_turn.turn},
        {"next", next_words(s.next_turn)},
        {"headline", said(s).first},
        {"advice", said(s).second},
        {"frames", frames()},
    };
}

std::optional<QVariantMap> AndroidAutoInView::act(Ref& plugin, const ivx::ViewCall& call, const Tell& tell) {
    if (call.operation == "end") return asked(plugin, ProjectionEnd{}, tell);   // a person's press, and nothing else
    if (call.operation == "connect") return asked(plugin, ProjectionConnect{}, tell);   // likewise
    if (call.operation == "show") {
        const auto c = call.arguments.value("shown").toString();
        ProjectionShow m{};
        m.shown = c == "full" ? PROJECTION_FULL : c == "simple" ? PROJECTION_SIMPLE : c == "card" ? PROJECTION_CARD : PROJECTION_CLASS_NONE;
        m.width = call.arguments.value("width").toUInt();
        m.height = call.arguments.value("height").toUInt();
        if (m.shown == PROJECTION_CLASS_NONE || !m.width || !m.height) return QVariantMap{{"done", false}, {"reason", "invalid"}};
        shown_last = call.arguments.value("token").toString();
        return asked(plugin, m, tell);
    }
    if (call.operation == "face") {   // a face is made: it is the one shown, before its size is known (no message)
        shown_last = call.arguments.value("token").toString();
        return QVariantMap{{"done", true}, {"reason", "ok"}};
    }
    if (call.operation == "withdraw") {   // a step of the pane is never an end: the session goes on
        const auto token = call.arguments.value("token").toString();
        if (token.isEmpty() || token != shown_last) return QVariantMap{{"done", true}, {"reason", "ok"}, {"kept", true}};
        shown_last.clear();
        return asked(plugin, ProjectionWithdraw{}, tell);
    }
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
