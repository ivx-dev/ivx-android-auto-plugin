// Copyright 2026 the IVX authors. GPL-3.0-or-later (ivx-android-auto-plugin, LICENSE).
//
// The stand-in engine: it speaks OpenAutoTransport side A as the patched OpenAutoCore does (engine/EVENTS.md), from a script,
// with no phone and no credential. Video is a clip we make ourselves (clips/make-clips.sh); audio is tones.
//
//   standin SCRIPT.yaml [--clips DIR] [--check]
//
// It writes one JSON line per thing it sends or receives on stdout, for tests and for a person reading along. The shared
// memory's name is IVX_AA_TRANSPORT_NAME's (transport patch 0002), else the engine's own.
//
// As the patched engine, it sends a heartbeat every 500 ms (engine patch 0010) and says whether it has the head unit's
// credential (0009). The stand-in needs none: it says "missing" only when IVX_AA_CERT_FILE or IVX_AA_KEY_FILE is given and
// names no readable file, as the engine does; with neither given it says "present".

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>

#include <open_auto_transport/transport.hpp>

#include "H264.hpp"
#include "Script.hpp"
#include "Tone.hpp"

namespace {

using buzz::wire::MsgType;
using Clock = std::chrono::steady_clock;
using namespace ivx::standin;

std::mutex outMutex;

std::string quote(const std::string& s) {
    std::string out = "\"";
    for (char c : s) {
        if (c == '"' || c == '\\') { out += '\\'; out += c; }
        else if (static_cast<unsigned char>(c) < 0x20) { char b[8]; std::snprintf(b, sizeof b, "\\u%04x", c); out += b; }
        else out += c;
    }
    return out + "\"";
}

void say(const std::string& event, const std::string& rest = {}) {
    std::lock_guard lk(outMutex);
    std::cout << "{\"event\":" << quote(event) << (rest.empty() ? "" : ",") << rest << "}" << std::endl;
}

std::string text(const void* data, size_t size) { return {static_cast<const char*>(data), size}; }

// Reads `"key":<value>` from flat JSON written by the frontend: enough for the replies the stand-in waits for.
std::string field(const std::string& json, const std::string& key) {
    const auto k = json.find("\"" + key + "\"");
    if (k == std::string::npos) return {};
    auto v = json.find(':', k);
    if (v == std::string::npos) return {};
    ++v;
    while (v < json.size() && json[v] == ' ') ++v;
    if (v < json.size() && json[v] == '"') {
        const auto e = json.find('"', v + 1);
        return e == std::string::npos ? std::string{} : json.substr(v + 1, e - v - 1);
    }
    auto e = json.find_first_of(",}", v);
    return json.substr(v, e - v);
}

uint64_t nowUs() {
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(Clock::now().time_since_epoch()).count());
}

struct Player {
    buzz::autoapp::Transport::Transport transport;
    std::string clipsDir;

    std::mutex mu;
    std::condition_variable cv;
    bool configured = false;
    std::map<uint64_t, std::string> replies;  // focus id -> the frontend's reply
    uint64_t nextFocusId = 1;
    std::atomic<bool> connected{false};
    std::atomic<bool> beating{false};
    std::vector<std::thread> streams;
    std::thread heart;

    // As engine patch 0009: both files readable, or the credential is missing
    static std::string credentialState() {
        const char* cert = std::getenv("IVX_AA_CERT_FILE");
        const char* key = std::getenv("IVX_AA_KEY_FILE");
        if (!cert && !key) return "present";   // the stand-in needs none
        const auto readable = [](const char* p) { return p && *p && std::ifstream(p).good(); };
        return readable(cert) && readable(key) ? "present" : "missing";
    }

    void credential() {
        const std::string state = credentialState();
        send(MsgType::CONTROL, 0, "{\"action\":\"credential\",\"state\":\"" + state + "\"}");
        say("credential", "\"state\":" + quote(state));
    }

    void listen() {
        transport.addTypeHandler(MsgType::CONFIGURATION, [this](uint64_t, const void* d, size_t n) {
            say("configuration_received", "\"bytes\":" + std::to_string(n));
            { std::lock_guard lk(mu); configured = true; }
            cv.notify_all();
        });
        transport.addTypeHandler(MsgType::FOCUS_REPLY, [this](uint64_t, const void* d, size_t n) {
            const auto s = text(d, n);
            const auto id = field(s, "id");
            say("focus_reply", "\"reply\":" + s);
            if (id.empty()) return;
            { std::lock_guard lk(mu); replies[std::stoull(id)] = s; }
            cv.notify_all();
        });
        transport.addTypeHandler(MsgType::CONTROL, [this](uint64_t, const void* d, size_t n) {
            const auto s = text(d, n);
            const auto action = field(s, "action");
            say("control_received", "\"action\":" + quote(action));
            if (action == "get_devices" || action == "scan_devices") deviceList();
            if (action == "get_credential") credential();
        });
        transport.addTypeHandler(MsgType::TOUCH, [](uint64_t, const void* d, size_t n) {
            // what the engine reads (InputSourceHandler::onTouchEvent): x, y in 0..1, the pointer, the action
            std::string rest = "\"bytes\":" + std::to_string(n);
            if (n == 16) {
                float x, y;
                uint32_t pointer, action;
                std::memcpy(&x, d, 4);
                std::memcpy(&y, static_cast<const char*>(d) + 4, 4);
                std::memcpy(&pointer, static_cast<const char*>(d) + 8, 4);
                std::memcpy(&action, static_cast<const char*>(d) + 12, 4);
                char b[96];
                std::snprintf(b, sizeof b, ",\"x\":%.4f,\"y\":%.4f,\"pointer\":%u,\"action\":%u", x, y, pointer, action);
                rest += b;
            }
            say("touch_received", rest);
        });
        // engine patch 0012: the key the frontend pressed, as the engine would send it to the phone
        transport.addTypeHandler(MsgType::KEY, [](uint64_t, const void* d, size_t n) {
            say("key_received", "\"key\":" + quote(field(text(d, n), "key")));
        });
        transport.addTypeHandler(MsgType::SENSOR, [](uint64_t, const void*, size_t n) { say("sensor_received", "\"bytes\":" + std::to_string(n)); });
        transport.addTypeHandler(MsgType::MICROPHONE_AUDIO, [](uint64_t, const void*, size_t n) { say("microphone_received", "\"bytes\":" + std::to_string(n)); });
    }

    void send(MsgType type, uint64_t ts, const std::string& s) { transport.send(type, ts, s.data(), s.size()); }

    void deviceList() {
        const std::string devices = connected
            ? R"([{"id":"standin","displayName":"Stand-in phone","transport":"wireless","status":"connected"}])"
            : "[]";
        send(MsgType::CONTROL, 0, "{\"action\":\"device_list\",\"devices\":" + devices + "}");
        say("device_list", "\"connected\":" + std::string(connected ? "true" : "false"));
    }

    bool waitConfig(double seconds) {
        send(MsgType::CONFIGURATION, 0, R"({"action":"request_config"})");
        say("configuration_requested");
        std::unique_lock lk(mu);
        const bool ok = cv.wait_for(lk, std::chrono::duration<double>(seconds), [this] { return configured; });
        if (!ok) say("configuration_missing");
        return ok;
    }

    // As engine patch 0002: ask, and take the frontend's answer; without one in 500 ms, LOSS or NATIVE.
    void focus(const Step& step) {
        uint64_t id;
        { std::lock_guard lk(mu); id = nextFocusId++; }
        const bool nav = step.arg("kind") == "nav";
        send(MsgType::FOCUS_REQUEST, 0,
             "{\"id\":" + std::to_string(id) + ",\"kind\":" + quote(step.arg("kind")) + ",\"request\":" + quote(step.arg("request")) + "}");
        say("focus_request", "\"id\":" + std::to_string(id) + ",\"kind\":" + quote(step.arg("kind")) + ",\"request\":" + quote(step.arg("request")));
        std::unique_lock lk(mu);
        if (!cv.wait_for(lk, std::chrono::milliseconds(500), [&] { return replies.count(id) > 0; }))
            say("focus_default", "\"id\":" + std::to_string(id) + ",\"answer\":" + quote(nav ? "NAV_FOCUS_NATIVE" : "AUDIO_FOCUS_STATE_LOSS"));
    }

    void video(const Step& step) {
        const std::string path = clipsDir + "/" + step.arg("file");
        std::ifstream in(path, std::ios::binary);
        if (!in) { say("video_missing", "\"file\":" + quote(step.arg("file"))); return; }
        const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        const Clip clip = splitAnnexB(bytes);
        const double fps = step.number("fps", 30);
        const double seconds = step.number("seconds", static_cast<double>(clip.frames.size()) / fps);
        streams.emplace_back([this, clip, fps, seconds, file = step.arg("file")] {
            transport.send(MsgType::VIDEO, 0, clip.config.data(), clip.config.size());
            say("video_start", "\"file\":" + quote(file) + ",\"frames\":" + std::to_string(clip.frames.size()));
            const auto start = Clock::now();
            size_t sent = 0;
            for (size_t i = 0; connected && !clip.frames.empty(); ++i) {
                const auto due = start + std::chrono::microseconds(static_cast<int64_t>(1e6 * static_cast<double>(i) / fps));
                if (std::chrono::duration<double>(due - start).count() >= seconds) break;
                std::this_thread::sleep_until(due);
                const auto& f = clip.frames[i % clip.frames.size()];
                transport.send(MsgType::VIDEO, nowUs(), f.data(), f.size());
                ++sent;
            }
            say("video_end", "\"sent\":" + std::to_string(sent));
        });
    }

    void audio(const Step& step) {
        static const std::map<std::string, MsgType> types = {
            {"media", MsgType::MEDIA_AUDIO}, {"guidance", MsgType::GUIDANCE_AUDIO},
            {"system", MsgType::SYSTEM_AUDIO}, {"telephony", MsgType::TELEPHONY_AUDIO}};
        const std::string stream = step.arg("stream");
        const auto fmt = formatOf(stream);
        const auto pcm = tone(step.number("hz", 440), step.number("seconds", 1), fmt);
        const MsgType type = types.at(stream);
        streams.emplace_back([this, pcm, fmt, type, stream] {
            const size_t chunk = static_cast<size_t>(fmt.rate / 50 * fmt.channels);  // 20 ms
            say("audio_start", "\"stream\":" + quote(stream) + ",\"rate\":" + std::to_string(fmt.rate) + ",\"channels\":" + std::to_string(fmt.channels));
            const auto start = Clock::now();
            size_t chunks = 0;
            for (size_t at = 0; at < pcm.size() && connected; at += chunk, ++chunks) {
                std::this_thread::sleep_until(start + std::chrono::milliseconds(20 * chunks));
                const size_t n = std::min(chunk, pcm.size() - at);
                transport.send(type, nowUs(), pcm.data() + at, n * sizeof(int16_t));
            }
            say("audio_end", "\"stream\":" + quote(stream) + ",\"chunks\":" + std::to_string(chunks));
        });
    }

    void status(const Step& step) {
        send(MsgType::STATUS, nowUs(),
             "{\"channel\":" + quote(step.arg("channel")) + ",\"message\":" + quote(step.arg("message")) + ",\"text\":" + quote(step.arg("text")) + "}");
        say("status", "\"channel\":" + quote(step.arg("channel")) + ",\"message\":" + quote(step.arg("message")));
    }

    void joinStreams() {
        for (auto& t : streams) if (t.joinable()) t.join();
        streams.clear();
    }

    int run(const std::vector<Step>& steps) {
        listen();
        if (!transport.startAsA(std::chrono::microseconds{1000})) { say("transport_failed"); return 2; }
        say("transport_started");
        // As engine patch 0010: a heartbeat every 500 ms, so the frontend knows when the engine is gone
        beating = true;
        heart = std::thread([this] {
            while (beating) {
                transport.send(MsgType::HEARTBEAT, nowUs(), "{}", 2);
                for (int i = 0; i < 5 && beating; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
            }
        });
        credential();
        const auto start = Clock::now();
        for (const auto& step : steps) {
            std::this_thread::sleep_until(start + std::chrono::microseconds(static_cast<int64_t>(step.at * 1e6)));
            if (step.what == "wait_config") {
                if (!waitConfig(step.number("seconds", 10)) && step.arg("required", "true") == "true") {
                    beating = false;
                    if (heart.joinable()) heart.join();
                    transport.stop();
                    return 3;
                }
            } else if (step.what == "session_start") {
                connected = true;
                deviceList();
            } else if (step.what == "session_end") {
                connected = false;
                joinStreams();
                deviceList();
            } else if (step.what == "video") {
                video(step);
            } else if (step.what == "audio") {
                audio(step);
            } else if (step.what == "focus") {
                focus(step);
            } else if (step.what == "status") {
                status(step);
            } else if (step.what == "crash") {
                say("crash");
                std::cout.flush();
                std::raise(SIGKILL);  // as a killed engine: no clean end, the shared memory left behind
            } else if (step.what == "end") {
                break;
            }
        }
        joinStreams();
        beating = false;
        if (heart.joinable()) heart.join();
        transport.stop();
        say("end");
        return 0;
    }
};

std::string clipsBesideBinary(const char* argv0) {
    std::string p(argv0);
    const auto slash = p.rfind('/');
    return (slash == std::string::npos ? std::string(".") : p.substr(0, slash)) + "/clips";
}

} // namespace

int main(int argc, char** argv) {
    std::string scriptPath, clips;
    bool checkOnly = false;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--clips" && i + 1 < argc) clips = argv[++i];
        else if (a == "--check") checkOnly = true;
        else if (scriptPath.empty()) scriptPath = a;
    }
    if (scriptPath.empty()) {
        std::cerr << "usage: standin SCRIPT.yaml [--clips DIR] [--check]\n";
        return 64;
    }
    std::ifstream in(scriptPath);
    if (!in) { std::cerr << "standin: cannot read " << scriptPath << "\n"; return 66; }
    std::stringstream body;
    body << in.rdbuf();
    const Parsed parsed = parseScript(body.str());
    if (!parsed.fault.empty()) { std::cerr << "standin: " << scriptPath << ": " << parsed.fault << "\n"; return 65; }
    if (checkOnly) { std::cout << scriptPath << ": " << parsed.steps.size() << " steps\n"; return 0; }
    Player player;
    player.clipsDir = clips.empty() ? clipsBesideBinary(argv[0]) : clips;
    return player.run(parsed.steps);
}
