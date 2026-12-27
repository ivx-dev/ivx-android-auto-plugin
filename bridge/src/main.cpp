// Copyright 2026 the IVX authors. GPL-3.0-or-later (ivx-android-auto-plugin, LICENSE).
//
// ivx-prj-bridge (IVX-PRJ-001 §3): the engine's frontend. OpenAutoTransport side B to the engine; the control socket to
// the manager (../apps/AndroidAutoPlugin/BRIDGE.md); the frame socket to the view (FRAMES.md); each role's sound to
// PipeWire.
//
//   ivx-prj-bridge [--control PATH] [--frames PATH] [--frames-group GROUP] [--view-user USER] [--video WxH] [--margins WxH] [--touch ui|video|picture]
//                  [--decoder ELEMENT] [--convert DESCRIPTION] [--audio-sink ELEMENT] [--audio-source ELEMENT] [--heartbeat-loss MS]
//
// The transport's shared memory is IVX_AA_TRANSPORT_NAME's (transport patch 0002), as the engine's. When the engine's
// heartbeat stops (engine patch 0010) the bridge tells the manager and ends with 3: Theia starts the two again. SIGTERM or
// SIGINT ends it with 0 within kStopWithin, whatever GStreamer or PipeWire wait for; a second one at once.

#include <execinfo.h>
#include <poll.h>
#include <pthread.h>
#include <sys/eventfd.h>
#include <pwd.h>
#include <unistd.h>

#include <array>
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <iostream>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <gst/gst.h>
#include <open_auto_transport/transport.hpp>

#include "Media.hpp"
#include "Session.hpp"
#include "Sockets.hpp"

namespace {

using namespace ivx::bridge;
using buzz::wire::MsgType;
using Clock = std::chrono::steady_clock;

std::atomic<bool> running{true};
std::atomic<int> signalled{0};
// The first signal ends the loop; a second one, the process at once (std::atomic<bool> is lock-free: safe in a handler)
void stop_signal(int n) {
    if (!running.exchange(false)) std::_Exit(0);
    signalled = n;
}

// The orderly end (the transport, the pipelines to NULL) is given this long; then the process ends anyway. A pipeline's
// state change may wait for PipeWire (a link, its thread), and systemd's stop would wait 90 s for it (the bench, 27 Dec).
constexpr std::chrono::milliseconds kStopWithin{1500};

void say(const std::string& line) { std::cerr << "ivx-prj-bridge: " << line << std::endl; }

// The main loop comes round every 100 ms. One that has not come round in kStuckAfter is held by a call that never
// returns (the bench, 27 Dec: at an unplug the loop stood still in a futex wait, the decoder's thread at 100%, and a phone
// plugged in again was never taken). Its stack goes to the journal, which says where, and the process ends with 3:
// systemd starts it again (Restart=always) and the manager hands it the phone anew.
constexpr std::chrono::seconds kStuckAfter{8};
std::atomic<int64_t> loop_beat{0};
pthread_t main_thread;
void main_stack(int) {
    void* frames[48];
    const int n = ::backtrace(frames, 48);
    static const char head[] = "ivx-prj-bridge: the main loop's stack:\n";
    (void)!::write(2, head, sizeof head - 1);
    ::backtrace_symbols_fd(frames, n, 2);
}
void watch_loop() {
    while (running) {
        std::this_thread::sleep_for(std::chrono::seconds(1));
        const auto beat = Clock::time_point(Clock::duration(loop_beat.load()));
        if (!running || beat == Clock::time_point{} || Clock::now() - beat < kStuckAfter) continue;
        say("the main loop has not come round in " +
            std::to_string(std::chrono::duration_cast<std::chrono::seconds>(Clock::now() - beat).count()) + " s: ending for a restart");
        ::pthread_kill(main_thread, SIGUSR1);
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        std::_Exit(3);
    }
}

// The time on what the engine sends the phone (a touch, a key, the microphone's sound): microseconds of the wall clock
// since 1970, as openauto's input service stamps them and the engine its pings. The steady clock's since the board's
// start reached the phone as events from decades ago: every tap heard, none taken (the bench, 27 Dec).
uint64_t now_us() {
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::system_clock::now().time_since_epoch()).count());
}

struct Options {
    std::string control = "/run/ivx-plugins/android-auto/bridge.sock";
    std::string frames = "/run/ivx-plugins/android-auto/frames.sock";
    std::string frames_group = "ivx-projection";   // the frame socket's group: the System UI's, not the whole plugin's
    std::string view_user = "agl-driver";          // the one user whose view is taken on it: the System UI's (its unit's User=)
    // IVX_AA_TOUCH (ui, video, picture; ui when unset or other): a marketplace update brings no unit, and the unit of
    // 0.1.4 passes no --touch (it loads /etc/ivx/android-auto.env, where the bench may set it); --touch, given, wins
    Settings settings = [] {
        Settings s;
        const char* t = std::getenv("IVX_AA_TOUCH");
        if (const auto a = Settings::touch_area(t ? t : "")) s.touch = *a;
        return s;
    }();
    std::string decoder = "avdec_h264";
    std::string convert = "videoconvert ! video/x-raw,format=BGRx";
    std::string audio_sink = "pw-play";
    std::string audio_source = "pw-record";
    int heartbeat_loss_ms = 2000;
};

bool options(int argc, char** argv, Options& o) {
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (i + 1 >= argc) return false;
        const std::string v = argv[++i];
        if (a == "--control") o.control = v;
        else if (a == "--frames") o.frames = v;
        else if (a == "--frames-group") o.frames_group = v;
        else if (a == "--view-user") o.view_user = v;
        else if (a == "--margins") {
            if (std::sscanf(v.c_str(), "%ux%u", &o.settings.width_margin, &o.settings.height_margin) != 2) return false;
        }
        else if (a == "--decoder") o.decoder = v;
        else if (a == "--touch") {
            const auto area = Settings::touch_area(v);
            if (!area) return false;
            o.settings.touch = *area;
        }
        else if (a == "--convert") o.convert = v;
        else if (a == "--audio-sink") o.audio_sink = v;
        else if (a == "--audio-source") o.audio_source = v;
        else if (a == "--heartbeat-loss") o.heartbeat_loss_ms = std::stoi(v);
        else if (a == "--video") {
            unsigned w = 0, h = 0;
            if (std::sscanf(v.c_str(), "%ux%u", &w, &h) != 2 || !Settings::size_known(w, h)) return false;
            o.settings.width = w;
            o.settings.height = h;
        } else {
            return false;
        }
    }
    return o.settings.margins_fit();
}

// What the transport's thread hands the main loop: the engine's words, never its data
struct Inbox {
    std::mutex mu;
    std::deque<std::pair<MsgType, std::string>> items;
    int wake = ::eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    void put(MsgType t, const void* d, size_t n) {
        {
            std::lock_guard lk(mu);
            items.emplace_back(t, std::string(static_cast<const char*>(d), n));
        }
        const uint64_t one = 1;
        (void)!::write(wake, &one, sizeof one);
    }
    std::deque<std::pair<MsgType, std::string>> take() {
        uint64_t n;
        (void)!::read(wake, &n, sizeof n);
        std::lock_guard lk(mu);
        return std::exchange(items, {});
    }
};

}  // namespace

int main(int argc, char** argv) {
    Options o;
    if (!options(argc, argv, o)) {
        std::cerr << "usage: ivx-prj-bridge [--control PATH] [--frames PATH] [--frames-group GROUP] [--view-user USER]\n"
                     "                      [--video 800x480|1280x720|1920x1080] [--margins WxH] [--decoder ELEMENT]\n"
                     "                      [--convert DESCRIPTION] [--audio-sink ELEMENT] [--audio-source ELEMENT] [--heartbeat-loss MS]\n";
        return 64;
    }
    gst_init(&argc, &argv);
    std::signal(SIGTERM, stop_signal);
    std::signal(SIGINT, stop_signal);
    {   // the watch of the main loop: backtrace's first call loads its library, never in the handler
        void* warm[1];
        ::backtrace(warm, 1);
        main_thread = ::pthread_self();
        std::signal(SIGUSR1, main_stack);
        std::thread(watch_loop).detach();
    }

    Session session(o.settings);
    Server control(o.control);
    Frames frames(o.frames);
    std::string error;
    if (!control.listen(error) || !frames.listen(error)) { say("cannot listen: " + error); return 2; }
    if (!frames.give(o.frames_group, error)) { say(error); return 2; }
    {
        std::vector<char> buf(16384);
        passwd pw{}, *found = nullptr;
        if (::getpwnam_r(o.view_user.c_str(), &pw, buf.data(), buf.size(), &found) != 0 || !found) { say("no user " + o.view_user); return 2; }
        frames.only(found->pw_uid);
    }
    const Settings& v = o.settings;
    if (v.width_margin || v.height_margin) frames.crop(v.width_margin / 2, v.height_margin / 2, v.width - v.width_margin, v.height - v.height_margin);

    // What the data plane reads, set by the main loop after each change of the session
    std::atomic<uint32_t> generation{0};
    std::atomic<bool> show{false}, up{false}, microphone{false};
    std::atomic<int> media_role{static_cast<int>(Role::Media)};

    buzz::autoapp::Transport::Transport transport;
    Video video(o.decoder, o.convert, [&](const Frame& f) { frames.offer(f, generation, show); });
    Audio audio(o.audio_sink, o.audio_source, [&](const void* d, size_t n) {
        if (up && microphone) transport.send(MsgType::MICROPHONE_AUDIO, now_us(), d, n);   // never outside the call and the assistant
    });
    if (!video.start(error)) { say("no decoder: " + error); return 2; }

    Inbox inbox;
    transport.setHandler([](uint64_t, const void*, size_t) {});
    transport.addTypeHandler(MsgType::VIDEO, [&](uint64_t, const void* d, size_t n) { video.push(d, n); });
    const auto sound = [&](MsgType t, Role r) {
        transport.addTypeHandler(t, [&audio, &media_role, r, t](uint64_t ts, const void* d, size_t n) {
            if (ts == 0) return;   // the stream's configuration (EVENTS.md): the format is the one the bridge offered
            audio.push(t == MsgType::MEDIA_AUDIO ? static_cast<Role>(media_role.load()) : r, d, n);
        });
    };
    sound(MsgType::MEDIA_AUDIO, Role::Media);
    sound(MsgType::GUIDANCE_AUDIO, Role::Guidance);
    sound(MsgType::SYSTEM_AUDIO, Role::System);
    sound(MsgType::TELEPHONY_AUDIO, Role::Call);
    for (const MsgType t : {MsgType::CONTROL, MsgType::FOCUS_REQUEST, MsgType::STATUS, MsgType::CONFIGURATION, MsgType::HEARTBEAT})
        transport.addTypeHandler(t, [&inbox, t](uint64_t, const void* d, size_t n) { inbox.put(t, d, n); });

    // The engine may come later than the bridge: side B is tried until it is there
    std::thread connector([&] {
        while (running && !transport.startAsB(std::chrono::milliseconds(500))) {}
        if (running) {
            up = true;
            inbox.put(MsgType::LOG, "up", 2);
        }
    });

    const auto flush = [&] {
        for (const auto& m : session.take_to_manager()) control.send(m);
        if (up) {
            for (const auto& e : session.take_to_engine()) {
                const MsgType t = e.type == ToEngine::Control ? MsgType::CONTROL
                                  : e.type == ToEngine::Sensor ? MsgType::SENSOR
                                  : e.type == ToEngine::FocusReply ? MsgType::FOCUS_REPLY
                                  : e.type == ToEngine::Key ? MsgType::KEY
                                                                   : MsgType::CONFIGURATION;
                transport.send(t, now_us(), e.body.data(), e.body.size());
            }
        }
        for (const auto& l : session.take_log()) say(l);
        generation = session.generation();
        show = session.frames_on();
        media_role = static_cast<int>(session.media_audio_role());
        std::array<bool, 5> open{};
        for (const Role r : kRoles) open[static_cast<size_t>(r)] = session.role_open(r);
        if (session.microphone_open() != microphone) say(session.microphone_open() ? "microphone opens" : "microphone closes");
        microphone = session.microphone_open();
        audio.apply(open, microphone, session.tokens());
    };

    say("listening; video " + std::to_string(o.settings.width) + "x" + std::to_string(o.settings.height) + ", margins " +
        std::to_string(o.settings.width_margin) + "x" + std::to_string(o.settings.height_margin) + ", touch " +
        (o.settings.touch == Settings::TouchArea::Ui ? "ui" : o.settings.touch == Settings::TouchArea::Video ? "video" : "picture") + ", decoder " + o.decoder);
    std::optional<Clock::time_point> heartbeat;
    // The device list asked again every 10 s, as upstream's reference frontend does while its device panel is open: a
    // change whose notice was missed is seen all the same. A list that says the same changes nothing.
    constexpr auto kListEvery = std::chrono::seconds(10);
    auto listed_at = Clock::now();
    int code = 0;
    while (running) {
        loop_beat = Clock::now().time_since_epoch().count();
        pollfd p[5] = {{control.listening(), POLLIN, 0}, {control.peer(), POLLIN, 0}, {frames.listening(), POLLIN, 0},
                       {frames.peer(), POLLIN, 0}, {inbox.wake, POLLIN, 0}};
        ::poll(p, 5, 100);
        if (!running) break;
        session.tick(Clock::now());   // a try due, a wait over (README.md, the connection's states)
        if (up && Clock::now() - listed_at >= kListEvery) {
            listed_at = Clock::now();
            transport.send(MsgType::CONTROL, 0, R"({"action":"get_devices"})", 25);
        }
        if (p[0].revents & POLLIN && control.accept()) session.manager_connected();
        if (p[1].fd >= 0 && p[1].revents) {
            if (const auto m = control.receive()) {
                if (!m->empty()) session.manager_packet(*m);
            } else {
                session.manager_gone();
            }
        }
        if (p[2].revents & POLLIN) {
            const uint64_t was = frames.refused();
            if (frames.accept()) say("view connected");
            else if (frames.refused() != was) say("a view refused");   // nothing more of it
        }
        if (p[3].fd >= 0 && p[3].revents) {
            if (const auto m = frames.receive()) {
                if (!m->empty())
                    if (const auto t = session.view_touch(*m); t && up)
                        transport.sendTouch(now_us(), {t->x, t->y, t->pointer, t->action});
            } else {
                say("view gone: the session goes on");
            }
        }
        if (p[4].revents & POLLIN) {
            for (const auto& [type, body] : inbox.take()) {
                switch (type) {
                    case MsgType::LOG:   // the transport is up: the configuration and the device list at once, not only when asked
                        say("engine's transport up");
                        session.engine_configuration_requested();
                        session.engine_control(R"({"action":"none"})");
                        if (up) transport.send(MsgType::CONTROL, 0, R"({"action":"get_devices"})", 25);
                        break;
                    case MsgType::CONFIGURATION:
                        if (body.find("request_config") != std::string::npos) session.engine_configuration_requested();
                        break;
                    case MsgType::CONTROL: session.engine_control(body); break;
                    case MsgType::FOCUS_REQUEST: session.engine_focus_request(body); break;
                    case MsgType::STATUS: session.engine_status(body); break;
                    case MsgType::HEARTBEAT:
                        if (!heartbeat) say("engine's heartbeat heard");
                        heartbeat = Clock::now();
                        break;
                    default: break;
                }
            }
        }
        if (heartbeat && Clock::now() - *heartbeat > std::chrono::milliseconds(o.heartbeat_loss_ms)) {
            session.engine_lost();
            flush();
            code = 3;
            break;
        }
        flush();
    }
    running = false;
    if (signalled) say(std::string("stopped by ") + (signalled == SIGINT ? "SIGINT" : "SIGTERM"));
    std::thread([code] {
        std::this_thread::sleep_for(kStopWithin);
        static const char line[] = "ivx-prj-bridge: the orderly end took too long: ended\n";
        (void)!::write(2, line, sizeof line - 1);
        std::_Exit(code);
    }).detach();
    if (connector.joinable()) connector.join();
    say("frames sent " + std::to_string(frames.sent()) + ", dropped " + std::to_string(frames.dropped()) + "; decoded " +
        std::to_string(video.decoded()) + "; touches dropped " + std::to_string(session.touches_dropped()));
    if (up) transport.stop();   // first: no more of the engine's data into the pipelines
    video.stop();
    audio.stop();               // every stream to NULL; one still starting is left to its own thread
    control.close();            // the manager hears the bridge go at once
    frames.close();
    say("ended");
    std::cerr.flush();
    std::_Exit(code);           // nothing of GStreamer's or PipeWire's threads is waited for at the process's end
}
