// Copyright 2026 the IVX authors. GPL-3.0-or-later (ivx-android-auto-plugin, LICENSE).
#include "Script.hpp"

#include <algorithm>
#include <set>
#include <sstream>

namespace ivx::standin {

std::string Step::arg(const std::string& key, const std::string& otherwise) const {
    auto it = args.find(key);
    return it == args.end() ? otherwise : it->second;
}

double Step::number(const std::string& key, double otherwise) const {
    auto it = args.find(key);
    if (it == args.end()) return otherwise;
    try { return std::stod(it->second); } catch (...) { return otherwise; }
}

static std::string trim(const std::string& s) {
    const auto a = s.find_first_not_of(" \t");
    if (a == std::string::npos) return {};
    const auto b = s.find_last_not_of(" \t");
    return s.substr(a, b - a + 1);
}

// Splits "k: v, k: "a, b", k: v" at commas outside quotes.
static bool pairs(const std::string& body, std::map<std::string, std::string>& out, std::string& why) {
    std::vector<std::string> parts;
    std::string cur;
    bool quoted = false;
    for (size_t i = 0; i < body.size(); ++i) {
        const char c = body[i];
        if (quoted && c == '\\' && i + 1 < body.size()) { cur += c; cur += body[++i]; continue; }   // \" and \\ in a quoted value
        if (c == '"') quoted = !quoted;
        if (c == ',' && !quoted) { parts.push_back(cur); cur.clear(); continue; }
        cur += c;
    }
    if (quoted) { why = "a quote is not closed"; return false; }
    if (!trim(cur).empty()) parts.push_back(cur);
    for (const auto& part : parts) {
        const auto colon = part.find(':');
        if (colon == std::string::npos) { why = "\"" + trim(part) + "\" is not key: value"; return false; }
        const std::string key = trim(part.substr(0, colon));
        std::string value = trim(part.substr(colon + 1));
        if (value.size() >= 2 && value.front() == '"' && value.back() == '"') {
            std::string plain;
            for (size_t i = 1; i + 1 < value.size(); ++i) {
                if (value[i] == '\\' && i + 2 < value.size()) ++i;   // YAML's \" and \\: the character itself
                plain += value[i];
            }
            value = plain;
        }
        if (key.empty()) { why = "a key is empty"; return false; }
        if (out.count(key)) { why = "\"" + key + "\" twice"; return false; }
        out[key] = value;
    }
    return true;
}

Parsed parseScript(const std::string& text) {
    Parsed parsed;
    std::istringstream lines(text);
    std::string line;
    int n = 0;
    while (std::getline(lines, line)) {
        ++n;
        std::string s = trim(line);
        if (s.empty() || s[0] == '#') continue;
        auto fail = [&](const std::string& why) { parsed.fault = "line " + std::to_string(n) + ": " + why; parsed.steps.clear(); return parsed; };
        if (s.rfind("- {", 0) != 0 || s.back() != '}') return fail("a step is `- {at: SECONDS, do: WHAT, ...}`");
        Step step;
        std::map<std::string, std::string> kv;
        std::string why;
        if (!pairs(s.substr(3, s.size() - 4), kv, why)) return fail(why);
        if (!kv.count("do")) return fail("no `do`");
        step.what = kv["do"];
        kv.erase("do");
        if (kv.count("at")) {
            try { step.at = std::stod(kv["at"]); } catch (...) { return fail("`at` is not a number"); }
            if (step.at < 0) return fail("`at` is before the start");
            kv.erase("at");
        }
        step.args = kv;
        if (auto bad = checkStep(step)) return fail(*bad);
        parsed.steps.push_back(step);
    }
    std::stable_sort(parsed.steps.begin(), parsed.steps.end(), [](const Step& a, const Step& b) { return a.at < b.at; });
    return parsed;
}

std::optional<std::string> checkStep(const Step& step) {
    static const std::map<std::string, std::set<std::string>> needs = {
        {"wait_config", {}},                          // ask the frontend for its configuration, as the engine does
        {"session_start", {}},                        // the stand-in phone is connected (device_list)
        {"session_end", {}},                          // it is gone (device_list)
        {"listed", {}},                               // it is plugged in, not connected (device_list): the frontend connects it
        {"drop", {}},                                 // its session ends by itself, it stays listed (device_list)
        {"video", {"file"}},                          // the clip's frames, with its codec configuration first; `seconds`
        {"audio", {"stream"}},                        // a tone: stream media|guidance|system|telephony; `hz`, `seconds`
        {"focus", {"kind", "request"}},               // a focusRequest: kind audio|nav, request AUDIO_FOCUS_*|NAV_FOCUS_*
        {"status", {"channel", "message"}},           // a status message: channel navigation|media|phone; `text`
        {"crash", {}},                                // the engine is killed: no clean end
        {"end", {}},                                  // the script's end
    };
    auto it = needs.find(step.what);
    if (it == needs.end()) return "no step \"" + step.what + "\"";
    for (const auto& key : it->second)
        if (!step.args.count(key)) return "\"" + step.what + "\" needs `" + key + "`";
    if (step.what == "audio") {
        static const std::set<std::string> streams = {"media", "guidance", "system", "telephony"};
        if (!streams.count(step.arg("stream"))) return "no audio stream \"" + step.arg("stream") + "\"";
    }
    if (step.what == "focus") {
        // What the phone may ask for (aap_protobuf's AudioFocusRequestType and NavFocusType), as engine patch 0002 forwards it.
        static const std::map<std::string, std::set<std::string>> requests = {
            {"audio", {"AUDIO_FOCUS_GAIN", "AUDIO_FOCUS_GAIN_TRANSIENT", "AUDIO_FOCUS_GAIN_TRANSIENT_MAY_DUCK", "AUDIO_FOCUS_RELEASE"}},
            {"nav", {"NAV_FOCUS_NATIVE", "NAV_FOCUS_PROJECTED"}}};
        auto kind = requests.find(step.arg("kind"));
        if (kind == requests.end()) return "focus kind is audio or nav";
        if (!kind->second.count(step.arg("request"))) return "no " + step.arg("kind") + " focus request \"" + step.arg("request") + "\"";
    }
    if (step.what == "status") {
        // The messages engine patch 0004 sends, by channel (engine/EVENTS.md).
        static const std::map<std::string, std::set<std::string>> messages = {
            {"navigation", {"NavigationStatus", "NavigationState", "NavigationCurrentPosition", "NavigationStatusStart", "NavigationStatusStop"}},
            {"media", {"MediaPlaybackStatus", "MediaPlaybackMetadata"}},
            {"phone", {"PhoneStatus", "PhoneStatusInput"}}};
        auto channel = messages.find(step.arg("channel"));
        if (channel == messages.end()) return "no status channel \"" + step.arg("channel") + "\"";
        if (!channel->second.count(step.arg("message"))) return "the engine sends no " + step.arg("channel") + " message \"" + step.arg("message") + "\"";
    }
    return std::nullopt;
}

} // namespace ivx::standin
