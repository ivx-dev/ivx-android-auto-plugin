// The manager's process against a stub of the bridge and a stand-in of the audio service:
//   manager_test MANAGER STUB SCRIPTS AUDIO [CASE]
//
// Each case starts its own stub bridge (tests/bridge/stub_bridge.py, playing one of standin/scripts as the bridge would
// tell it), its own audio service (tests/audio/audio_standin.cc: audiod's node port, answering as the case says) and its
// own manager, and asks the manager over TIPC as the shell and Nina would. The stub writes down every command the manager
// sends it, and takes the engine's own default for a focus request that is not answered in 500 ms; the audio service
// writes down every ask. Apache-2.0.
//
// IVX-PRJ-001 §4 and §6, the host tests of WP02: AA-T01/PRJ-T01 the simple face never has the phone's picture; PRJ-T02 a
// step of the pane does not restart the session; PRJ-T03 every grant is given back at the end and at the engine's loss;
// AA-T03 one guidance; a session ending never hangs up (§6.6); AA-T05 nothing of the phone's content in the log.
#include "NodeRef.hh"
#include "TipcMux.hh"
#include "lib/AndroidAutoPlugin.hh"
#include "lib/ivx_plugin_codecs.hh"

#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <map>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

extern char** environ;

namespace rt = ::theia::runtime;
using namespace system_android_auto;
using namespace system_ivx_plugin;

static std::string manager_bin, stub_py, scripts, audio_bin;
static std::vector<pid_t> children;
static std::vector<std::string> scratch;

static void cleanup() {
    for (pid_t p : children) if (p > 0) kill(p, SIGKILL);
    for (pid_t p : children) if (p > 0) waitpid(p, nullptr, 0);
    children.clear();
    for (const auto& d : scratch) std::system(("rm -rf '" + d + "'").c_str());
    scratch.clear();
}

#define CHECK(c) do { if (!(c)) { std::fprintf(stderr, "Failed at %d: %s\n", __LINE__, #c); cleanup(); std::_Exit(1); } } while (false)

static void sleep_ms(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

static pid_t spawn(const std::vector<std::string>& argv, const std::vector<std::string>& env_extra, int out_fd = -1, int in_fd = -1) {
    std::vector<char*> a;
    for (const auto& s : argv) a.push_back(const_cast<char*>(s.c_str()));
    a.push_back(nullptr);
    std::vector<std::string> env;
    for (char** e = environ; *e; ++e) env.emplace_back(*e);
    for (const auto& e : env_extra) env.push_back(e);
    std::vector<char*> ep;
    for (auto& e : env) ep.push_back(const_cast<char*>(e.c_str()));
    ep.push_back(nullptr);
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    if (out_fd >= 0) {
        posix_spawn_file_actions_adddup2(&fa, out_fd, 1);
        posix_spawn_file_actions_adddup2(&fa, out_fd, 2);
    }
    if (in_fd >= 0) posix_spawn_file_actions_adddup2(&fa, in_fd, 0);
    pid_t pid = 0;
    const int r = posix_spawn(&pid, a[0], &fa, nullptr, a.data(), ep.data());
    posix_spawn_file_actions_destroy(&fa);
    CHECK(r == 0);
    children.push_back(pid);
    return pid;
}

static std::string read_file(const std::string& path) {
    std::ifstream f(path);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}

template <size_t N> static std::string text(const char (&s)[N]) { return std::string(s, strnlen(s, N)); }

// ---- the rig ---------------------------------------------------------------------------------------------------
struct Rig {
    std::string dir, socket, log, out, config, audio_log;
    pid_t stub = 0, manager = 0, audio = 0;
    int stub_out = -1, audio_in = -1;

    Rig() {
        dir = "/tmp/prj-XXXXXX";    // a short path: a unix socket's name is at most 107 bytes
        CHECK(mkdtemp(dir.data()));
        scratch.push_back(dir);
        socket = dir + "/bridge.sock";
        log = dir + "/bridge.log";
        out = dir + "/manager.log";
        config = dir + "/android_auto.json";
        audio_log = dir + "/audio.log";
        std::ofstream(config) << "{\"package\": \"system.android_auto\", \"nodes\": {\"android_auto_plugin\": {\"bridge\": \""
                              << socket << "\", \"stand_in\": true}}}\n";
    }
    ~Rig() {
        cleanup();
        if (stub_out >= 0) close(stub_out);
        if (audio_in >= 0) close(audio_in);
    }

    // The audio service, there before the manager asks it; `say` tells it how to answer and what to decide
    void start_audio(int nth = 1) {   // nth: its how manyth start in this rig, as its log says each
        int in[2];
        CHECK(pipe(in) == 0);
        const int fd = open(audio_log.c_str(), O_WRONLY | O_CREAT | O_APPEND, 0600);
        CHECK(fd >= 0);
        audio = spawn({audio_bin}, {}, fd, in[0]);
        close(fd);
        close(in[0]);
        audio_in = in[1];
        CHECK(until_audio({"listening"}, nth));
    }
    void say(const std::string& command) {
        const int before = audio_lines({"ok"});
        const std::string line = command + "\n";
        CHECK(write(audio_in, line.data(), line.size()) == ssize_t(line.size()));
        if (command != "quit") CHECK(until_audio({"ok"}, before + 1));
    }
    void stop_audio() {
        say("quit");
        int status = 0;
        waitpid(audio, &status, 0);
        for (auto& p : children) if (p == audio) p = 0;
    }
    int audio_lines(const std::vector<std::string>& all) { return count(audio_log, all); }
    bool until_audio(const std::vector<std::string>& all, int n = 1, int ms = 5000) {
        const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
        while (std::chrono::steady_clock::now() < end) {
            if (audio_lines(all) >= n) return true;
            sleep_ms(20);
        }
        return audio_lines(all) >= n;
    }
    static int count(const std::string& file, const std::vector<std::string>& all) {
        std::istringstream in(read_file(file));
        int n = 0;
        for (std::string line; std::getline(in, line);) {
            bool every = true;
            for (const auto& a : all) every = every && line.find(a) != std::string::npos;
            n += every;
        }
        return n;
    }

    // The stub, listening before the manager is there or after
    void start_bridge(const std::string& script, int hello = 1) {
        int p[2];
        CHECK(pipe(p) == 0);
        if (stub_out >= 0) close(stub_out);
        stub = spawn({"/usr/bin/python3", "-I", stub_py, "--socket", socket, "--script", scripts + "/" + script, "--log", log,
                      "--hello", std::to_string(hello)}, {}, p[1]);
        close(p[1]);
        std::string seen;
        char buf[256];
        const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (std::chrono::steady_clock::now() < end && seen.find("listening") == std::string::npos) {
            const ssize_t n = read(p[0], buf, sizeof buf);
            if (n <= 0) break;
            seen.append(buf, size_t(n));
        }
        stub_out = p[0];
        if (seen.find("listening") == std::string::npos) std::fprintf(stderr, "the stub said: %s\n", seen.c_str());
        CHECK(seen.find("listening") != std::string::npos);
    }
    int stop_bridge() {   // its exit status
        int status = 0;
        kill(stub, SIGKILL);
        waitpid(stub, &status, 0);
        for (auto& p : children) if (p == stub) p = 0;
        return status;
    }

    void start_manager() {
        if (!audio) start_audio();
        const int fd = open(out.c_str(), O_WRONLY | O_CREAT | O_APPEND, 0600);
        CHECK(fd >= 0);
        manager = spawn({manager_bin}, {"THEIA_CONFIG=" + config}, fd);
        close(fd);
        CHECK(now().has_stamp);
    }

    void up(const std::string& script) {
        start_bridge(script);
        start_manager();
    }

    // The manager, asked over TIPC
    struct Manager { static constexpr const char* kNodeName = "android_auto_plugin"; };
    template <class Answer, class Request> Answer ask(const Request& m) {
        rt::RemoteRef<Manager, 0xD0495301u, 29u> ref;
        for (int i = 0; i < 100 && !ref.connect(100); ++i) sleep_ms(50);
        const auto r = rt::call<Answer>(ref, m, 0, 5000);
        if (r.tag != rt::CallTag::Reply) {
            int status = 0;
            const bool gone = manager > 0 && waitpid(manager, &status, WNOHANG) == manager;
            std::fprintf(stderr, "the manager's answer: tag %d%s\n", int(r.tag), gone ? " (it is gone)" : "");
        }
        CHECK(r.tag == rt::CallTag::Reply);
        return r.reply;
    }
    ProjectionState now() { return ask<ProjectionState>(ProjectionNow{}); }
    bool until(const std::function<bool(const ProjectionState&)>& ok, int ms = 5000) {
        const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
        while (std::chrono::steady_clock::now() < end) {
            if (ok(now())) return true;
            sleep_ms(20);
        }
        return ok(now());
    }
    static ProjectionLease lease(const ProjectionState& s, ProjectionRole r) {
        for (size_t i = 0; i < s.roles_count; ++i) if (s.roles[i].role == r) return s.roles[i].lease;
        return PROJECTION_LEASE_NONE;
    }

    ProjectionAnswer show(ProjectionClass c, uint32_t w, uint32_t h) {
        ProjectionShow m{};
        m.shown = c;
        m.width = w;
        m.height = h;
        return ask<ProjectionAnswer>(m);
    }
    // The audio service grants what it is asked unless told otherwise: the role's lease held
    void granted(ProjectionRole r) {
        CHECK(until([&](const ProjectionState& s) { return lease(s, r) == PROJECTION_GRANTED; }));
    }

    // The stub's log: how many lines have all of these
    int lines(const std::vector<std::string>& all) { return count(log, all); }
    bool until_lines(const std::vector<std::string>& all, int count = 1, int ms = 5000) {
        const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
        while (std::chrono::steady_clock::now() < end) {
            if (lines(all) >= count) return true;
            sleep_ms(20);
        }
        return lines(all) >= count;
    }
    bool ready() { return until([](const ProjectionState& s) { return s.phase == PROJECTION_READY; }); }
};

// ---- the cases -------------------------------------------------------------------------------------------------

// No bridge yet: the manager answers, idle, the car counted as driving; the bridge comes and is met
static void no_bridge_yet() {
    Rig r;
    r.start_manager();
    const auto s = r.now();
    CHECK(s.phase == PROJECTION_IDLE);
    CHECK(s.driving);
    CHECK(s.generation == 0);
    CHECK(r.show(PROJECTION_FULL, 1280, 400).reason == PLUGIN_REFUSED);
    r.start_bridge("quiet.yaml");
    CHECK(r.until_lines({"\"got\"", "\"command\": \"hello\"", "\"version\": 1"}));
    CHECK(r.until_lines({"\"got\"", "\"command\": \"car\"", "\"driving\": true"}));
    CHECK(r.now().phase == PROJECTION_IDLE);
}

// standin/scripts/session-start.yaml: attached, negotiating, a session; the phone's navigation focus, media's lease
// asked of the audio service and answered to the phone from it; what plays
static void session_start() {
    Rig r;
    r.up("session-start.yaml");
    CHECK(r.ready());
    auto s = r.now();
    CHECK(s.generation == 1);
    CHECK(s.transport == PROJECTION_USB);
    CHECK(text(s.phone) == "Stand-in phone 7");
    CHECK(s.width == 800 && s.height == 480);
    CHECK(r.until([](const ProjectionState& s) { return s.nav_projected; }));
    CHECK(r.until_lines({"\"got\"", "\"focus_reply\"", "\"id\": 1", "NAV_FOCUS_PROJECTED"}));
    r.granted(PROJECTION_MEDIA);
    CHECK(r.until_lines({"\"got\"", "\"focus_reply\"", "\"id\": 2", "\"AUDIO_FOCUS_STATE_GAIN\""}));
    CHECK(r.until_lines({"\"got\"", "\"command\": \"lease\"", "\"role\": \"media\"", "\"lease\": \"granted\""}));
    // Asked of the audio service by the part's role: media is its Music; System is asked for the whole session
    CHECK(r.audio_lines({"asked Request role=Music mode=Gain duration=0 service=android-auto"}) == 1);
    CHECK(r.audio_lines({"asked Request role=System mode=Gain duration=0 service=android-auto"}) == 1);
    r.granted(PROJECTION_SYSTEM);
    CHECK(r.until([](const ProjectionState& s) { return s.now_playing.playing; }));
    s = r.now();
    CHECK(Rig::lease(s, PROJECTION_MEDIA) == PROJECTION_GRANTED);
    CHECK(text(s.now_playing.title) == "Stand-in song of the test");
    CHECK(r.lines({"focus_default"}) == 0);
}

// Not answered in time: the engine's default (loss) is the phone's answer, the manager says nothing after it, and the
// audio service's late answer is refused
static void focus_not_answered() {
    Rig r;
    r.start_audio();
    r.say("answer Music pending");   // asked, and no decision comes
    r.up("session-start.yaml");
    CHECK(r.until([](const ProjectionState& s) { return Rig::lease(s, PROJECTION_MEDIA) == PROJECTION_ASKED; }));
    CHECK(r.until_lines({"\"focus_default\": 2"}, 1, 2000));
    CHECK(r.until([](const ProjectionState& s) { return Rig::lease(s, PROJECTION_MEDIA) == PROJECTION_LEASE_NONE; }));
    // Given back, as the phone has been answered loss; the service's late grant is of nothing the manager holds
    CHECK(r.until_audio({"asked Release lease=2"}));   // lease 1 is System's, asked as the session began
    r.say("restore Music");
    sleep_ms(300);
    CHECK(r.lines({"\"got\"", "\"focus_reply\"", "\"id\": 2"}) == 0);
    CHECK(r.lines({"late_reply"}) == 0);
    CHECK(Rig::lease(r.now(), PROJECTION_MEDIA) == PROJECTION_LEASE_NONE);
}

// AA-T01, PRJ-T01, PRJ-T02: the card and the simple face never have the picture; a step of the pane is a grant of
// another size, never a new session
static void faces_and_steps() {
    Rig r;
    r.up("session-only.yaml");
    CHECK(r.ready());
    CHECK(r.show(PROJECTION_CARD, 0, 0).reason == PLUGIN_OK);
    CHECK(r.until_lines({"\"command\": \"present\"", "\"shown\": \"card\"", "\"frames\": false"}));
    CHECK(r.show(PROJECTION_SIMPLE, 455, 400).reason == PLUGIN_OK);
    CHECK(r.until_lines({"\"command\": \"present\"", "\"shown\": \"simple\"", "\"frames\": false", "\"width\": 455"}));
    auto a = r.show(PROJECTION_FULL, 910, 400);
    CHECK(a.reason == PLUGIN_OK);
    CHECK(a.state.phase == PROJECTION_PRESENTING && a.state.shown == PROJECTION_FULL);
    CHECK(r.until_lines({"\"command\": \"present\"", "\"frames\": true", "\"generation\": 1", "\"width\": 910"}));
    a = r.show(PROJECTION_FULL, 1280, 400);
    CHECK(a.reason == PLUGIN_OK);
    CHECK(a.state.generation == 1);
    CHECK(r.until_lines({"\"command\": \"present\"", "\"frames\": true", "\"generation\": 1", "\"width\": 1280"}));
    CHECK(r.show(PROJECTION_SIMPLE, 640, 400).reason == PLUGIN_OK);
    CHECK(r.until_lines({"\"command\": \"present\"", "\"shown\": \"simple\"", "\"frames\": false", "\"width\": 640"}));
    // The same steps under the System UI's top bar, which takes 62 of the 400
    CHECK(r.show(PROJECTION_FULL, 910, 338).reason == PLUGIN_OK);
    CHECK(r.until_lines({"\"command\": \"present\"", "\"frames\": true", "\"generation\": 1", "\"height\": 338"}));
    CHECK(r.show(PROJECTION_SIMPLE, 455, 338).reason == PLUGIN_OK);
    // A larger screen's grant, in its own pixels (the bench Pi's 1680x1050)
    CHECK(r.show(PROJECTION_FULL, 1194, 1033).reason == PLUGIN_OK);
    CHECK(r.until_lines({"\"command\": \"present\"", "\"frames\": true", "\"width\": 1194"}));
    // Sizes no screen has, and no class
    CHECK(r.show(PROJECTION_FULL, 63, 400).reason == PLUGIN_INVALID);
    CHECK(r.show(PROJECTION_FULL, 1280, 5000).reason == PLUGIN_INVALID);
    CHECK(r.show(PROJECTION_SIMPLE, 0, 400).reason == PLUGIN_INVALID);
    CHECK(r.show(PROJECTION_CLASS_NONE, 0, 0).reason == PLUGIN_INVALID);
    // Never a simple or card grant with frames, never an end: the session went on through every step
    CHECK(r.lines({"\"shown\": \"simple\"", "\"frames\": true"}) == 0);
    CHECK(r.lines({"\"shown\": \"card\"", "\"frames\": true"}) == 0);
    CHECK(r.lines({"\"command\": \"end\""}) == 0);
    a = r.ask<ProjectionAnswer>(ProjectionWithdraw{});
    CHECK(a.reason == PLUGIN_OK);
    CHECK(a.state.phase == PROJECTION_READY && a.state.shown == PROJECTION_CLASS_NONE);
    CHECK(r.until_lines({"\"command\": \"withdraw\"", "\"generation\": 1"}));
    CHECK(r.ask<ProjectionAnswer>(ProjectionWithdraw{}).reason == PLUGIN_REFUSED);
    CHECK(r.now().generation == 1);
}

// What needs a session is refused without one
static void refused_without_a_session() {
    Rig r;
    r.up("quiet.yaml");
    CHECK(r.until_lines({"\"command\": \"hello\""}));
    CHECK(r.show(PROJECTION_FULL, 1280, 400).reason == PLUGIN_REFUSED);
    CHECK(r.ask<ProjectionAnswer>(ProjectionWithdraw{}).reason == PLUGIN_REFUSED);
    CHECK(r.ask<ProjectionAnswer>(ProjectionEnd{}).reason == PLUGIN_REFUSED);
    ProjectionMedia m{};
    m.play = true;
    CHECK(r.ask<ProjectionAnswer>(m).reason == PLUGIN_REFUSED);
    CHECK(r.audio_lines({"asked Request"}) == 0);   // no session, nothing asked of the audio service
    CHECK(r.lines({"\"command\": \"present\""}) == 0);
    CHECK(r.lines({"\"command\": \"media\""}) == 0);
}

// standin/scripts/call.yaml: the phone's call during media takes the CALL role, not the assistant's; the session ended
// by the person during the call sends the bridge its end and nothing else: no hang-up (§6.6)
static void call_is_the_call_role() {
    Rig r;
    r.up("call.yaml");
    CHECK(r.ready());
    r.granted(PROJECTION_MEDIA);
    CHECK(r.until([](const ProjectionState& s) { return s.calling; }, 6000));
    r.granted(PROJECTION_CALL);
    auto s = r.now();
    CHECK(Rig::lease(s, PROJECTION_ASSISTANT) == PROJECTION_LEASE_NONE);
    CHECK(r.audio_lines({"asked Request role=Call mode=Gain"}) == 1);
    // A call taken: media is ducked by the audio service's word alone, never by the manager
    CHECK(Rig::lease(s, PROJECTION_MEDIA) == PROJECTION_GRANTED);
    sleep_ms(200);
    CHECK(Rig::lease(r.now(), PROJECTION_MEDIA) == PROJECTION_GRANTED);
    r.say("duck Music");
    CHECK(r.until([](const ProjectionState& s) { return Rig::lease(s, PROJECTION_MEDIA) == PROJECTION_DUCKED; }));
    CHECK(r.until_lines({"\"got\"", "\"command\": \"lease\"", "\"role\": \"media\"", "\"lease\": \"ducked\""}));
    CHECK(r.until_lines({"\"got\"", "\"focus_reply\"", "\"AUDIO_FOCUS_STATE_GAIN_TRANSIENT\""}));
    CHECK(r.until([](const ProjectionState& s) { return !s.calling; }, 6000));
    // The phone gives back all it held, then asks for media again
    CHECK(r.until([](const ProjectionState& s) { return Rig::lease(s, PROJECTION_CALL) == PROJECTION_LEASE_NONE; }));
    r.granted(PROJECTION_MEDIA);
    CHECK(r.lines({"focus_default"}) == 0);
}

static void end_during_a_call_hangs_nothing_up() {
    Rig r;
    r.up("call.yaml");
    CHECK(r.ready());
    r.granted(PROJECTION_MEDIA);
    CHECK(r.until([](const ProjectionState& s) { return s.calling; }, 6000));
    r.granted(PROJECTION_CALL);
    CHECK(r.until_lines({"\"got\"", "\"command\": \"lease\"", "\"role\": \"call\""}));   // the stub has written all so far
    const int before = r.lines({"\"got\""});
    const auto a = r.ask<ProjectionAnswer>(ProjectionEnd{});
    CHECK(a.reason == PLUGIN_OK);
    CHECK(a.state.phase == PROJECTION_RELEASING);
    // PRJ-T03: every grant given back at once, before the bridge confirms
    for (size_t i = 0; i < a.state.roles_count; ++i) CHECK(a.state.roles[i].lease == PROJECTION_LEASE_NONE);
    // and to the audio service: media's, the call's and System's (leases 1 to 3 in the order asked)
    CHECK(r.until_audio({"asked Release lease="}, 3));
    for (const char* l : {"lease=1", "lease=2", "lease=3"}) CHECK(r.audio_lines({"asked Release", l}) == 1);
    CHECK(r.until([](const ProjectionState& s) { return s.phase == PROJECTION_DISCONNECTED; }));
    sleep_ms(200);
    if (r.lines({"\"got\""}) != before + 1) std::fprintf(stderr, "%s\n", read_file(r.log).c_str());
    CHECK(r.lines({"\"got\""}) == before + 1);
    CHECK(r.lines({"\"got\"", "\"command\": \"end\"", "\"generation\": 1"}) == 1);
}

// standin/scripts/guidance.yaml with native navigation guiding: the phone's request for navigation's focus is answered
// native, so one guidance (AA-T03); its prompt still asks the guidance role of the audio service, whose rule it is
static void one_guidance() {
    Rig r;
    r.start_manager();
    ProjectionNativeGuidance g{};
    g.on = true;
    CHECK(r.ask<ProjectionAnswer>(g).reason == PLUGIN_OK);
    r.start_bridge("guidance.yaml");
    CHECK(r.ready());
    CHECK(r.until_lines({"\"got\"", "\"focus_reply\"", "\"id\": 1", "NAV_FOCUS_NATIVE"}));
    CHECK(!r.now().nav_projected);
    CHECK(r.until([](const ProjectionState& s) { return s.next_turn.guiding; }, 3000));
    r.granted(PROJECTION_GUIDANCE);
    CHECK(r.until_lines({"\"got\"", "\"focus_reply\"", "\"id\": 2", "\"AUDIO_FOCUS_STATE_GAIN_TRANSIENT\""}));
    CHECK(r.lines({"NAV_FOCUS_PROJECTED", "\"got\""}) == 0);
    CHECK(r.audio_lines({"asked Request role=Navigation mode=GainTransientMayDuck duration=15000"}) == 1);
}

// Native navigation starting while the phone holds navigation's focus: the last started wins
static void native_guidance_takes_over() {
    Rig r;
    r.up("guidance.yaml");
    CHECK(r.until([](const ProjectionState& s) { return s.nav_projected; }));
    ProjectionNativeGuidance g{};
    g.on = true;
    const auto a = r.ask<ProjectionAnswer>(g);
    CHECK(a.reason == PLUGIN_OK);
    CHECK(!a.state.nav_projected);
}

// standin/scripts/killed-engine.yaml: the engine killed during projection; the manager fails with `engine` and every
// grant is gone (PRJ-T03). Theia starts it again: its hello ends the failure, and the next session is the next generation
static void killed_engine() {
    Rig r;
    r.up("killed-engine.yaml");
    CHECK(r.ready());
    CHECK(r.show(PROJECTION_FULL, 1280, 400).reason == PLUGIN_OK);
    CHECK(r.until([](const ProjectionState& s) { return s.phase == PROJECTION_FAILED; }, 5000));
    auto s = r.now();
    CHECK(s.problem == PROJECTION_ENGINE);
    CHECK(s.shown == PROJECTION_CLASS_NONE);
    for (size_t i = 0; i < s.roles_count; ++i) CHECK(s.roles[i].lease == PROJECTION_LEASE_NONE);
    CHECK(text(s.phone).empty());
    int status = 0;
    waitpid(r.stub, &status, 0);
    for (auto& p : children) if (p == r.stub) p = 0;
    CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 137);
    CHECK(r.show(PROJECTION_FULL, 1280, 400).reason == PLUGIN_REFUSED);
    r.start_bridge("session-only.yaml");
    CHECK(r.ready());
    s = r.now();
    CHECK(s.generation == 2);
    CHECK(s.problem == PROJECTION_NO_PROBLEM);
    CHECK(s.connection == 1);   // the same phone on the same cable: its screen does not come up a second time
}

// The engine killed while the phone held media's lease: given back at once
static void killed_engine_gives_back_the_lease() {
    Rig r;
    r.up("session-start.yaml");
    CHECK(r.ready());
    r.granted(PROJECTION_MEDIA);
    CHECK(Rig::lease(r.now(), PROJECTION_MEDIA) == PROJECTION_GRANTED);
    r.stop_bridge();
    CHECK(r.until([](const ProjectionState& s) { return s.phase == PROJECTION_FAILED; }));
    const auto s = r.now();
    CHECK(s.problem == PROJECTION_ENGINE);
    for (size_t i = 0; i < s.roles_count; ++i) CHECK(s.roles[i].lease == PROJECTION_LEASE_NONE);
    CHECK(r.until_audio({"asked Release lease="}, 2));   // media's and System's, to the audio service
}

// standin/scripts/session-end.yaml: the phone gives back its focus and leaves; idle, nothing held, nothing kept
static void session_end() {
    Rig r;
    r.up("session-end.yaml");
    CHECK(r.ready());
    CHECK(r.until_lines({"\"got\"", "\"focus_reply\"", "\"id\": 1", "\"AUDIO_FOCUS_STATE_LOSS\""}, 1, 5000));
    CHECK(r.until_lines({"\"got\"", "\"focus_reply\"", "\"id\": 2", "NAV_FOCUS_NATIVE"}, 1, 5000));
    CHECK(r.until([](const ProjectionState& s) { return s.phase == PROJECTION_IDLE; }, 5000));
    const auto s = r.now();
    CHECK(s.problem == PROJECTION_NO_PROBLEM);
    CHECK(s.transport == PROJECTION_TRANSPORT_UNKNOWN);
    CHECK(text(s.phone).empty());
    CHECK(!s.nav_projected);
    CHECK(s.generation == 1);
    for (size_t i = 0; i < s.roles_count; ++i) CHECK(s.roles[i].lease == PROJECTION_LEASE_NONE);
}

// A ducked grant is a grant to the phone: it plays at full level and never ducks itself (§6.4, AUD-T30). The audio
// service's later word on a held lease goes to the bridge, which plays the role's stream by it; a lost one is silence
static void ducked_is_a_grant_to_the_phone() {
    Rig r;
    r.start_audio();
    r.say("answer Music duck");   // granted, ducked under another source from the start
    r.up("session-start.yaml");
    CHECK(r.ready());
    CHECK(r.until([](const ProjectionState& s) { return Rig::lease(s, PROJECTION_MEDIA) == PROJECTION_DUCKED; }));
    CHECK(r.until_lines({"\"got\"", "\"focus_reply\"", "\"id\": 2", "\"AUDIO_FOCUS_STATE_GAIN\""}));
    CHECK(r.until_lines({"\"got\"", "\"command\": \"lease\"", "\"lease\": \"ducked\"", "\"role\": \"media\""}));
    r.say("restore Music");
    CHECK(r.until_lines({"\"got\"", "\"command\": \"lease\"", "\"lease\": \"granted\"", "\"role\": \"media\""}));
    r.say("pause Music");   // another source paused it: silent, and it may come back
    CHECK(r.until([](const ProjectionState& s) { return Rig::lease(s, PROJECTION_MEDIA) == PROJECTION_LOST; }));
    r.say("restore Music");
    CHECK(r.until([](const ProjectionState& s) { return Rig::lease(s, PROJECTION_MEDIA) == PROJECTION_GRANTED; }));
    r.say("lose Music");    // revoked: the lease is over
    CHECK(r.until_lines({"\"got\"", "\"command\": \"lease\"", "\"lease\": \"lost\"", "\"role\": \"media\""}, 2));
    CHECK(Rig::lease(r.now(), PROJECTION_MEDIA) == PROJECTION_LOST);
    // A revoked lease is not held: a further word on it changes nothing
    r.say("restore Music");
    sleep_ms(300);
    CHECK(Rig::lease(r.now(), PROJECTION_MEDIA) == PROJECTION_LOST);
    CHECK(r.lines({"\"got\"", "\"focus_reply\"", "\"id\": 2"}) == 1);
}

// The audio service refuses media's lease: the phone is answered loss at once, not by the engine's default
static void refused_is_loss() {
    Rig r;
    r.start_audio();
    r.say("answer Music deny");
    r.up("session-start.yaml");
    CHECK(r.until_lines({"\"got\"", "\"focus_reply\"", "\"id\": 2", "\"AUDIO_FOCUS_STATE_LOSS\""}));
    CHECK(Rig::lease(r.now(), PROJECTION_MEDIA) == PROJECTION_LOST);
    sleep_ms(300);
    CHECK(r.lines({"\"focus_default\": 2"}) == 0);
}

// The audio service goes away: what it granted is no more, each held role silent at once; a new one is asked anew
static void audio_service_gone() {
    Rig r;
    r.up("session-start.yaml");
    CHECK(r.ready());
    r.granted(PROJECTION_MEDIA);
    r.stop_audio();
    CHECK(r.until([](const ProjectionState& s) { return Rig::lease(s, PROJECTION_MEDIA) == PROJECTION_LOST; }));
    CHECK(r.until_lines({"\"got\"", "\"command\": \"lease\"", "\"lease\": \"lost\"", "\"role\": \"media\""}));
}

// The phone is unplugged and plugged in again (standin/scripts/two-sessions.yaml): the connection is told, by which the shell
// brings the phone's screen up once and takes it away; none, and then the next
static void unplugged_and_plugged_again() {
    Rig r;
    r.start_manager();
    CHECK(r.now().connection == 0);
    r.start_bridge("two-sessions.yaml");
    CHECK(r.until([](const ProjectionState& s) { return s.connection == 1 && s.phase == PROJECTION_READY; }));
    CHECK(r.until([](const ProjectionState& s) { return s.connection == 0; }));
    CHECK(r.until([](const ProjectionState& s) { return s.connection == 2 && s.phase == PROJECTION_READY; }));
}

static void generations() {
    Rig r;
    r.up("two-sessions.yaml");
    CHECK(r.until([](const ProjectionState& s) { return s.generation == 2 && s.phase == PROJECTION_READY; }, 5000));
}

// The person ends it from the view or Nina: the bridge is told, with the generation; it confirms and the manager is
// disconnected (the phone is still there), not idle
static void ended_by_the_person() {
    Rig r;
    r.up("session-only.yaml");
    CHECK(r.ready());
    CHECK(r.show(PROJECTION_FULL, 1280, 400).reason == PLUGIN_OK);
    CHECK(r.ask<ProjectionAnswer>(ProjectionEnd{}).reason == PLUGIN_OK);
    CHECK(r.until_lines({"\"got\"", "\"command\": \"end\"", "\"generation\": 1"}));
    CHECK(r.until_lines({"\"sent\"", "\"why\": \"person\""}));
    CHECK(r.until([](const ProjectionState& s) { return s.phase == PROJECTION_DISCONNECTED; }));
    CHECK(r.ask<ProjectionAnswer>(ProjectionEnd{}).reason == PLUGIN_REFUSED);
}

// AA-S02: Disconnect, then Connect without unplugging: disconnected (not idle) with every lease given back; Connect is
// the bridge's `connect`, and a new session of the next generation, shown again
static void disconnect_then_connect() {
    Rig r;
    r.up("session-start.yaml");
    CHECK(r.ready());
    r.granted(PROJECTION_MEDIA);
    CHECK(r.show(PROJECTION_FULL, 1280, 400).reason == PLUGIN_OK);
    CHECK(r.ask<ProjectionAnswer>(ProjectionConnect{}).reason == PLUGIN_REFUSED);   // in a session
    auto a = r.ask<ProjectionAnswer>(ProjectionEnd{});
    CHECK(a.reason == PLUGIN_OK);
    for (size_t i = 0; i < a.state.roles_count; ++i) CHECK(a.state.roles[i].lease == PROJECTION_LEASE_NONE);
    CHECK(r.until([](const ProjectionState& s) { return s.phase == PROJECTION_DISCONNECTED; }));
    sleep_ms(300);
    CHECK(r.now().phase == PROJECTION_DISCONNECTED);
    CHECK(r.show(PROJECTION_FULL, 1280, 400).reason == PLUGIN_REFUSED);
    a = r.ask<ProjectionAnswer>(ProjectionConnect{});
    CHECK(a.reason == PLUGIN_OK);
    CHECK(a.state.phase == PROJECTION_ATTACHED);
    CHECK(r.until_lines({"\"got\"", "\"command\": \"connect\""}));
    CHECK(r.until([](const ProjectionState& s) { return s.phase == PROJECTION_READY && s.generation == 2; }));
    CHECK(r.show(PROJECTION_FULL, 1280, 400).reason == PLUGIN_OK);
    CHECK(r.until_lines({"\"got\"", "\"command\": \"present\"", "\"generation\": 2", "\"frames\": true"}));
    CHECK(r.ask<ProjectionAnswer>(ProjectionConnect{}).reason == PLUGIN_REFUSED);
}

// AA-S08: the phone asks media's focus before the session is ready (a media app that resumes as it connects): held,
// and answered GAIN from the audio service's grant once the session is there, before the engine's default
static void focus_before_ready_is_held() {
    Rig r;
    r.up("focus-before-session.yaml");
    CHECK(r.ready());
    r.granted(PROJECTION_MEDIA);
    CHECK(r.until_lines({"\"got\"", "\"focus_reply\"", "\"id\": 1", "\"AUDIO_FOCUS_STATE_GAIN\""}));
    CHECK(r.audio_lines({"asked Request role=Music mode=Gain"}) == 1);
    sleep_ms(300);
    CHECK(r.lines({"focus_default"}) == 0);
    CHECK(r.lines({"\"got\"", "\"focus_reply\"", "AUDIO_FOCUS_STATE_LOSS"}) == 0);
}

// The audio service restarted (with PipeWire, on the bench): its grants are lost at once; when it is back, the manager
// asks again for what the phone still holds (media) and for System's, and the session goes on with its generation. The
// phone, told GAIN once, is not answered again.
static void audio_service_back() {
    Rig r;
    r.up("session-start.yaml");
    CHECK(r.ready());
    r.granted(PROJECTION_MEDIA);
    r.granted(PROJECTION_SYSTEM);
    r.stop_audio();
    CHECK(r.until([](const ProjectionState& s) { return Rig::lease(s, PROJECTION_MEDIA) == PROJECTION_LOST; }));
    CHECK(r.until_lines({"\"got\"", "\"command\": \"lease\"", "\"lease\": \"lost\"", "\"role\": \"media\""}));
    r.start_audio(2);
    CHECK(r.until([](const ProjectionState& s) {
        return Rig::lease(s, PROJECTION_MEDIA) == PROJECTION_GRANTED && Rig::lease(s, PROJECTION_SYSTEM) == PROJECTION_GRANTED;
    }, 5000));
    CHECK(r.until_lines({"\"got\"", "\"command\": \"lease\"", "\"lease\": \"granted\"", "\"role\": \"media\""}, 2));
    CHECK(r.audio_lines({"asked Request role=Music mode=Gain"}) == 2);
    CHECK(r.audio_lines({"asked Request role=System mode=Gain"}) == 2);
    const auto s = r.now();
    CHECK(s.phase == PROJECTION_READY && s.generation == 1);
    CHECK(r.lines({"\"got\"", "\"focus_reply\"", "\"id\": 2"}) == 1);
}

// No head unit credential: failed with its reason; a phone attached is not taken; its leaving ends the failure
static void no_credential() {
    Rig r;
    r.up("no-credential.yaml");
    CHECK(r.until([](const ProjectionState& s) { return s.phase == PROJECTION_FAILED && s.problem == PROJECTION_NO_CREDENTIAL; }));
    CHECK(r.until_lines({"\"sent\"", "\"event\": \"attached\""}));
    sleep_ms(200);
    CHECK(r.now().phase == PROJECTION_FAILED);
    CHECK(r.until([](const ProjectionState& s) { return s.phase == PROJECTION_IDLE && s.problem == PROJECTION_NO_PROBLEM; }));
}

// Packets that are not one flat object are dropped and what follows is read; a bridge of another version is not read
static void not_a_message() {
    Rig r;
    r.up("not-a-message.yaml");
    CHECK(r.ready());
    CHECK(r.now().generation == 1);
}

static void another_version() {
    Rig r;
    r.start_bridge("session-only.yaml", 2);
    r.start_manager();
    CHECK(r.until_lines({"\"sent\"", "\"event\": \"session\""}));
    sleep_ms(300);
    CHECK(r.now().phase == PROJECTION_IDLE);
}

// The car's two readings go to the bridge, and again to a bridge that comes later; nothing else (never a position, D2)
static void car_readings() {
    Rig r;
    r.start_manager();
    ProjectionCar c{};
    c.driving = false;
    c.night = true;
    auto a = r.ask<ProjectionAnswer>(c);
    CHECK(a.reason == PLUGIN_OK);
    CHECK(!a.state.driving);
    r.start_bridge("quiet.yaml");
    CHECK(r.until_lines({"\"got\": {\"command\": \"car\", \"driving\": false, \"night\": true}"}));
    c.driving = true;
    c.night = false;
    CHECK(r.ask<ProjectionAnswer>(c).reason == PLUGIN_OK);
    CHECK(r.until_lines({"\"got\": {\"command\": \"car\", \"driving\": true, \"night\": false}"}));
}

// Nina's play and pause, the card's key: to the phone, in a session only
static void media_key() {
    Rig r;
    r.up("session-only.yaml");
    CHECK(r.ready());
    ProjectionMedia m{};
    m.play = false;
    CHECK(r.ask<ProjectionAnswer>(m).reason == PLUGIN_OK);
    CHECK(r.until_lines({"\"got\"", "\"command\": \"media\"", "\"play\": false", "\"generation\": 1"}));
}

// AA-T05: after sessions with a label, a title, a road and a call, none of the phone's words is in the manager's log
static void nothing_of_the_phone_in_the_log() {
    Rig r;
    r.up("guidance.yaml");
    CHECK(r.ready());
    r.granted(PROJECTION_GUIDANCE);
    CHECK(r.until([](const ProjectionState& s) { return s.next_turn.guiding && text(s.next_turn.road) == "Stand-in road"; }));
    r.stop_bridge();
    r.start_bridge("session-start.yaml");
    CHECK(r.until([](const ProjectionState& s) { return s.now_playing.playing; }, 5000));
    const std::string out = read_file(r.out);
    CHECK(!out.empty());                                   // the control: the log is read, and has the session in it
    CHECK(out.find("session") != std::string::npos);
    CHECK(out.find("Stand-in phone") == std::string::npos);
    CHECK(out.find("Stand-in song") == std::string::npos);
    CHECK(out.find("Stand-in road") == std::string::npos);
}

int main(int argc, char** argv) {
    if (argc < 5) {
        std::fprintf(stderr, "manager_test MANAGER STUB SCRIPTS AUDIO [CASE]\n");
        return 2;
    }
    char real[4096];
    manager_bin = realpath(argv[1], real) ? real : argv[1];
    stub_py = realpath(argv[2], real) ? real : argv[2];
    scripts = realpath(argv[3], real) ? real : argv[3];
    audio_bin = realpath(argv[4], real) ? real : argv[4];
    signal(SIGPIPE, SIG_IGN);
    rt::TipcMux mux;   // the replies to our calls come in through the process's TIPC mux
    rt::set_process_mux(&mux);
    mux.start();
    const std::map<std::string, void (*)()> cases = {
        {"another_version", another_version},
        {"audio_service_back", audio_service_back},
        {"audio_service_gone", audio_service_gone},
        {"call_is_the_call_role", call_is_the_call_role},
        {"car_readings", car_readings},
        {"ducked_is_a_grant_to_the_phone", ducked_is_a_grant_to_the_phone},
        {"disconnect_then_connect", disconnect_then_connect},
        {"end_during_a_call_hangs_nothing_up", end_during_a_call_hangs_nothing_up},
        {"ended_by_the_person", ended_by_the_person},
        {"faces_and_steps", faces_and_steps},
        {"focus_before_ready_is_held", focus_before_ready_is_held},
        {"focus_not_answered", focus_not_answered},
        {"generations", generations},
        {"unplugged_and_plugged_again", unplugged_and_plugged_again},
        {"killed_engine", killed_engine},
        {"killed_engine_gives_back_the_lease", killed_engine_gives_back_the_lease},
        {"media_key", media_key},
        {"native_guidance_takes_over", native_guidance_takes_over},
        {"no_bridge_yet", no_bridge_yet},
        {"no_credential", no_credential},
        {"not_a_message", not_a_message},
        {"nothing_of_the_phone_in_the_log", nothing_of_the_phone_in_the_log},
        {"one_guidance", one_guidance},
        {"refused_is_loss", refused_is_loss},
        {"refused_without_a_session", refused_without_a_session},
        {"session_end", session_end},
        {"session_start", session_start},
    };
    const char* only = argc > 5 ? argv[5] : std::getenv("PRJ_CASE");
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
