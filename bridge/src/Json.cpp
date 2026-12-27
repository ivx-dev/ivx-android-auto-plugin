// Copyright 2026 the IVX authors. GPL-3.0-or-later (ivx-android-auto-plugin, LICENSE).
#include "Json.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace ivx::bridge::json {

const Value* Value::get(const std::string& key) const {
    if (kind != Object) return nullptr;
    const auto i = fields.find(key);
    return i == fields.end() ? nullptr : &i->second;
}

std::string Value::str(const std::string& key) const {
    const Value* v = get(key);
    return v && v->kind == Text ? v->text : std::string();
}

std::optional<int64_t> Value::whole_number(const std::string& key) const {
    const Value* v = get(key);
    if (!v || v->kind != Number || !v->whole) return std::nullopt;
    return static_cast<int64_t>(v->number);
}

std::optional<bool> Value::boolean(const std::string& key) const {
    const Value* v = get(key);
    if (!v || v->kind != Flag) return std::nullopt;
    return v->flag;
}

namespace {

struct Reader {
    std::string_view s;
    size_t at = 0;
    int depth = 0;

    void space() { while (at < s.size() && (s[at] == ' ' || s[at] == '\t' || s[at] == '\n' || s[at] == '\r')) ++at; }
    bool eat(char c) { space(); if (at < s.size() && s[at] == c) { ++at; return true; } return false; }
    bool word(std::string_view w) { if (s.substr(at, w.size()) == w) { at += w.size(); return true; } return false; }

    static void utf8(std::string& out, uint32_t cp) {
        if (cp < 0x80) out += static_cast<char>(cp);
        else if (cp < 0x800) { out += static_cast<char>(0xC0 | (cp >> 6)); out += static_cast<char>(0x80 | (cp & 0x3F)); }
        else if (cp < 0x10000) { out += static_cast<char>(0xE0 | (cp >> 12)); out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F)); out += static_cast<char>(0x80 | (cp & 0x3F)); }
        else { out += static_cast<char>(0xF0 | (cp >> 18)); out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F)); out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F)); out += static_cast<char>(0x80 | (cp & 0x3F)); }
    }

    bool hex4(uint32_t& v) {
        if (at + 4 > s.size()) return false;
        v = 0;
        for (int i = 0; i < 4; ++i) {
            const char c = s[at++];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= c - '0';
            else if (c >= 'a' && c <= 'f') v |= c - 'a' + 10;
            else if (c >= 'A' && c <= 'F') v |= c - 'A' + 10;
            else return false;
        }
        return true;
    }

    bool string(std::string& out) {
        if (at >= s.size() || s[at] != '"') return false;
        ++at;
        while (at < s.size()) {
            const char c = s[at++];
            if (c == '"') return true;
            if (static_cast<unsigned char>(c) < 0x20) return false;
            if (c != '\\') { out += c; continue; }
            if (at >= s.size()) return false;
            const char e = s[at++];
            switch (e) {
                case '"': out += '"'; break;
                case '\\': out += '\\'; break;
                case '/': out += '/'; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case 'n': out += '\n'; break;
                case 'r': out += '\r'; break;
                case 't': out += '\t'; break;
                case 'u': {
                    uint32_t cp;
                    if (!hex4(cp)) return false;
                    if (cp >= 0xD800 && cp < 0xDC00 && s.substr(at, 2) == "\\u") {
                        at += 2;
                        uint32_t lo;
                        if (!hex4(lo) || lo < 0xDC00 || lo >= 0xE000) return false;
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                    }
                    utf8(out, cp);
                    break;
                }
                default: return false;
            }
        }
        return false;
    }

    bool value(Value& v) {
        space();
        if (at >= s.size()) return false;
        const char c = s[at];
        if (c == '{' || c == '[') {
            if (++depth > 16) return false;
            ++at;
            const bool object = c == '{';
            v.kind = object ? Value::Object : Value::Array;
            if (eat(object ? '}' : ']')) { --depth; return true; }
            do {
                if (object) {
                    space();
                    std::string key;
                    if (!string(key) || !eat(':')) return false;
                    Value item;
                    if (!value(item)) return false;
                    v.fields[key] = std::move(item);
                } else {
                    Value item;
                    if (!value(item)) return false;
                    v.items.push_back(std::move(item));
                }
            } while (eat(','));
            if (!eat(object ? '}' : ']')) return false;
            --depth;
            return true;
        }
        if (c == '"') { v.kind = Value::Text; return string(v.text); }
        if (word("true")) { v.kind = Value::Flag; v.flag = true; return true; }
        if (word("false")) { v.kind = Value::Flag; v.flag = false; return true; }
        if (word("null")) { v.kind = Value::Null; return true; }
        // a number
        const size_t start = at;
        if (s[at] == '-') ++at;
        bool digits = false, whole = true;
        while (at < s.size() && s[at] >= '0' && s[at] <= '9') { ++at; digits = true; }
        if (at < s.size() && s[at] == '.') { whole = false; ++at; while (at < s.size() && s[at] >= '0' && s[at] <= '9') ++at; }
        if (at < s.size() && (s[at] == 'e' || s[at] == 'E')) {
            whole = false; ++at;
            if (at < s.size() && (s[at] == '+' || s[at] == '-')) ++at;
            while (at < s.size() && s[at] >= '0' && s[at] <= '9') ++at;
        }
        if (!digits) return false;
        const std::string n(s.substr(start, at - start));
        v.kind = Value::Number;
        v.number = std::strtod(n.c_str(), nullptr);
        v.whole = whole && std::fabs(v.number) < 9.0e15;
        return std::isfinite(v.number);
    }
};

}  // namespace

std::optional<Value> parse(std::string_view text) {
    Reader r{text};
    Value v;
    if (!r.value(v)) return std::nullopt;
    r.space();
    if (r.at != text.size()) return std::nullopt;
    return v;
}

std::string quote(std::string_view s) {
    std::string out = "\"";
    for (const char c : s) {
        if (c == '"' || c == '\\') { out += '\\'; out += c; }
        else if (c == '\n') out += "\\n";
        else if (static_cast<unsigned char>(c) < 0x20) { char b[8]; std::snprintf(b, sizeof b, "\\u%04x", c); out += b; }
        else out += c;
    }
    return out + "\"";
}

Writer& Writer::set(const std::string& key, const std::string& v) { fields_[key] = quote(v); return *this; }
Writer& Writer::set(const std::string& key, int64_t v) { fields_[key] = std::to_string(v); return *this; }
Writer& Writer::set(const std::string& key, bool v) { fields_[key] = v ? "true" : "false"; return *this; }
Writer& Writer::raw(const std::string& key, const std::string& json) { fields_[key] = json; return *this; }

std::string Writer::dump() const {
    std::string out = "{";
    bool first = true;
    for (const auto& [k, v] : fields_) {
        if (!first) out += ',';
        first = false;
        out += quote(k) + ':' + v;
    }
    return out + "}";
}

}  // namespace ivx::bridge::json
