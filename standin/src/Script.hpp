// Copyright 2026 the IVX authors. GPL-3.0-or-later (ivx-android-auto-plugin, LICENSE).
// A stand-in session's script: one step per line, a YAML flow mapping, as `- {at: 0.5, do: video, file: clip-800x480.h264}`.
// Keys and values are plain words or "quoted text"; `#` starts a comment; empty lines are skipped.
#pragma once

#include <map>
#include <optional>
#include <string>
#include <vector>

namespace ivx::standin {

struct Step {
    double at = 0;                           // seconds from the start
    std::string what;                        // the `do` key
    std::map<std::string, std::string> args; // the rest
    std::string arg(const std::string& key, const std::string& otherwise = {}) const;
    double number(const std::string& key, double otherwise) const;
};

// The steps in order of `at`, or the first fault as "line N: why".
struct Parsed {
    std::vector<Step> steps;
    std::string fault;
};

Parsed parseScript(const std::string& text);

// What each step may be, and the keys it needs.
std::optional<std::string> checkStep(const Step& step);

} // namespace ivx::standin
