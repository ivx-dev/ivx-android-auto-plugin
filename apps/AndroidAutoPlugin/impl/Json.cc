// One flat JSON object (Json.hh). Apache-2.0.
#include "impl/Json.hh"

#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace prj::json {
namespace {

struct Reader {
    const std::string& s;
    size_t at = 0;

    void space() { while (at < s.size() && (s[at] == ' ' || s[at] == '\t' || s[at] == '\n' || s[at] == '\r')) ++at; }
    bool eat(char c) {
        space();
        if (at < s.size() && s[at] == c) { ++at; return true; }
        return false;
    }
    static void utf8(std::string& out, uint32_t c) {
        if (c < 0x80) out += char(c);
        else if (c < 0x800) { out += char(0xC0 | (c >> 6)); out += char(0x80 | (c & 0x3F)); }
        else if (c < 0x10000) { out += char(0xE0 | (c >> 12)); out += char(0x80 | ((c >> 6) & 0x3F)); out += char(0x80 | (c & 0x3F)); }
        else { out += char(0xF0 | (c >> 18)); out += char(0x80 | ((c >> 12) & 0x3F)); out += char(0x80 | ((c >> 6) & 0x3F)); out += char(0x80 | (c & 0x3F)); }
    }
    std::optional<uint32_t> hex4() {
        if (at + 4 > s.size()) return std::nullopt;
        uint32_t v = 0;
        for (int i = 0; i < 4; ++i) {
            const char c = s[at++];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= uint32_t(c - '0');
            else if (c >= 'a' && c <= 'f') v |= uint32_t(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') v |= uint32_t(c - 'A' + 10);
            else return std::nullopt;
        }
        return v;
    }
    std::optional<std::string> string() {
        if (!eat('"')) return std::nullopt;
        std::string out;
        while (at < s.size()) {
            const char c = s[at++];
            if (c == '"') return out;
            if (static_cast<unsigned char>(c) < 0x20) return std::nullopt;
            if (c != '\\') { out += c; continue; }
            if (at >= s.size()) return std::nullopt;
            switch (s[at++]) {
                case '"': out += '"'; break;
                case '\\': out += '\\'; break;
                case '/': out += '/'; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case 'n': out += '\n'; break;
                case 'r': out += '\r'; break;
                case 't': out += '\t'; break;
                case 'u': {
                    auto c1 = hex4();
                    if (!c1) return std::nullopt;
                    uint32_t code = *c1;
                    if (code >= 0xD800 && code < 0xDC00) {   // a pair: the second half must follow
                        if (at + 2 > s.size() || s[at] != '\\' || s[at + 1] != 'u') return std::nullopt;
                        at += 2;
                        auto c2 = hex4();
                        if (!c2 || *c2 < 0xDC00 || *c2 >= 0xE000) return std::nullopt;
                        code = 0x10000 + ((code - 0xD800) << 10) + (*c2 - 0xDC00);
                    } else if (code >= 0xDC00 && code < 0xE000) {
                        return std::nullopt;
                    }
                    utf8(out, code);
                    break;
                }
                default: return std::nullopt;
            }
        }
        return std::nullopt;
    }
    std::optional<Value> value() {
        space();
        if (at >= s.size()) return std::nullopt;
        Value v;
        if (s[at] == '"') {
            auto t = string();
            if (!t) return std::nullopt;
            v.text = *t;
            return v;
        }
        if (s.compare(at, 4, "true") == 0) { at += 4; v.kind = Value::Kind::Bool; v.flag = true; return v; }
        if (s.compare(at, 5, "false") == 0) { at += 5; v.kind = Value::Kind::Bool; return v; }
        // A number as JSON writes it
        const size_t from = at;
        if (s[at] == '-') ++at;
        if (at >= s.size() || s[at] < '0' || s[at] > '9') return std::nullopt;
        if (s[at] == '0') ++at;
        else while (at < s.size() && s[at] >= '0' && s[at] <= '9') ++at;
        if (at < s.size() && s[at] == '.') {
            ++at;
            if (at >= s.size() || s[at] < '0' || s[at] > '9') return std::nullopt;
            while (at < s.size() && s[at] >= '0' && s[at] <= '9') ++at;
        }
        if (at < s.size() && (s[at] == 'e' || s[at] == 'E')) {
            ++at;
            if (at < s.size() && (s[at] == '+' || s[at] == '-')) ++at;
            if (at >= s.size() || s[at] < '0' || s[at] > '9') return std::nullopt;
            while (at < s.size() && s[at] >= '0' && s[at] <= '9') ++at;
        }
        v.kind = Value::Kind::Number;
        v.number = std::strtod(s.substr(from, at - from).c_str(), nullptr);
        return v;
    }
};

void quoted(std::string& out, const std::string& t) {
    out += '"';
    for (const char c : t) {
        if (c == '"') out += "\\\"";
        else if (c == '\\') out += "\\\\";
        else if (static_cast<unsigned char>(c) < 0x20) {
            char u[8];
            std::snprintf(u, sizeof u, "\\u%04x", unsigned(static_cast<unsigned char>(c)));
            out += u;
        } else out += c;
    }
    out += '"';
}

}  // namespace

std::optional<Object> Object::parse(const std::string& text) {
    Reader r{text};
    Object o;
    if (!r.eat('{')) return std::nullopt;
    if (!r.eat('}')) {
        do {
            auto name = r.string();
            if (!name || !r.eat(':')) return std::nullopt;
            auto v = r.value();
            if (!v || o.values_.count(*name)) return std::nullopt;
            o.values_[*name] = *v;
        } while (r.eat(','));
        if (!r.eat('}')) return std::nullopt;
    }
    r.space();
    if (r.at != text.size()) return std::nullopt;
    return o;
}

Object& Object::set(const std::string& name, const std::string& text) {
    Value v;
    v.text = text;
    values_[name] = v;
    return *this;
}

Object& Object::set(const std::string& name, uint32_t number) {
    Value v;
    v.kind = Value::Kind::Number;
    v.number = number;
    values_[name] = v;
    return *this;
}

Object& Object::set(const std::string& name, bool flag) {
    Value v;
    v.kind = Value::Kind::Bool;
    v.flag = flag;
    values_[name] = v;
    return *this;
}

std::string Object::dump() const {
    std::string out = "{";
    for (const auto& [name, v] : values_) {
        if (out.size() > 1) out += ',';
        quoted(out, name);
        out += ':';
        switch (v.kind) {
            case Value::Kind::Text: quoted(out, v.text); break;
            case Value::Kind::Bool: out += v.flag ? "true" : "false"; break;
            case Value::Kind::Number: out += std::to_string(uint64_t(v.number)); break;   // set() takes whole numbers only
        }
    }
    return out + "}";
}

std::string Object::text(const std::string& name, const std::string& fallback) const {
    const auto i = values_.find(name);
    return i != values_.end() && i->second.kind == Value::Kind::Text ? i->second.text : fallback;
}

std::optional<uint32_t> Object::number(const std::string& name) const {
    const auto i = values_.find(name);
    if (i == values_.end() || i->second.kind != Value::Kind::Number) return std::nullopt;
    const double d = i->second.number;
    if (!(d >= 0) || d > 4294967295.0 || std::floor(d) != d) return std::nullopt;
    return uint32_t(d);
}

std::optional<bool> Object::flag(const std::string& name) const {
    const auto i = values_.find(name);
    if (i == values_.end() || i->second.kind != Value::Kind::Bool) return std::nullopt;
    return i->second.flag;
}

}  // namespace prj::json
