// Copyright 2026 the IVX authors. GPL-3.0-or-later (ivx-android-auto-plugin, LICENSE).
//
// JSON as the bridge meets it: the manager's flat objects (../apps/AndroidAutoPlugin/BRIDGE.md), the engine's control
// messages (a device list is an array of objects) and the view's touches. A small reader and a writer of flat objects.
#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ivx::bridge::json {

struct Value {
    enum Kind { Null, Flag, Number, Text, Array, Object } kind = Null;
    bool flag = false;
    double number = 0;
    bool whole = false;              // the number had no fraction nor exponent
    std::string text;
    std::vector<Value> items;
    std::map<std::string, Value> fields;

    const Value* get(const std::string& key) const;   // a field of an object, or none
    std::string str(const std::string& key) const;    // a text field, else ""
    std::optional<int64_t> whole_number(const std::string& key) const;
    std::optional<bool> boolean(const std::string& key) const;
};

// The whole text as one value; none if it is not JSON, or has more after it, or nests deeper than 16.
std::optional<Value> parse(std::string_view text);

// A flat object, written in the order of its fields' names.
class Writer {
public:
    Writer& set(const std::string& key, const std::string& v);
    Writer& set(const std::string& key, const char* v) { return set(key, std::string(v)); }
    Writer& set(const std::string& key, int64_t v);
    Writer& set(const std::string& key, uint32_t v) { return set(key, static_cast<int64_t>(v)); }
    Writer& set(const std::string& key, int v) { return set(key, static_cast<int64_t>(v)); }
    Writer& set(const std::string& key, bool v);
    Writer& raw(const std::string& key, const std::string& json);   // a value already written
    std::string dump() const;

private:
    std::map<std::string, std::string> fields_;
};

std::string quote(std::string_view s);

}  // namespace ivx::bridge::json
