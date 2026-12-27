// Copyright 2026 the IVX authors. GPL-3.0-or-later (ivx-android-auto-plugin, LICENSE).
#include "TextFormat.hpp"

#include <cctype>
#include <map>

namespace ivx::bridge::text {

namespace {

struct Reader {
    std::string_view s;
    size_t at = 0;

    void space() {
        for (;;) {
            while (at < s.size() && (s[at] == ' ' || s[at] == '\t' || s[at] == '\n' || s[at] == '\r' || s[at] == ',' || s[at] == ';')) ++at;
            if (at < s.size() && s[at] == '#') { while (at < s.size() && s[at] != '\n') ++at; continue; }
            return;
        }
    }
    static bool ident_char(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '.' || c == '-' || c == '+'; }

    bool name(std::string& out) {
        space();
        if (at < s.size() && s[at] == '[') {   // an extension's name: [a.b.c]
            const auto e = s.find(']', at);
            if (e == std::string_view::npos) return false;
            out = std::string(s.substr(at, e - at + 1));
            at = e + 1;
            return true;
        }
        const size_t start = at;
        while (at < s.size() && ident_char(s[at])) ++at;
        out = std::string(s.substr(start, at - start));
        return !out.empty();
    }

    bool quoted(std::string& out) {
        // adjacent strings are one, as in the format
        bool any = false;
        for (;;) {
            space();
            if (at >= s.size() || (s[at] != '"' && s[at] != '\'')) return any;
            const char q = s[at++];
            any = true;
            for (;;) {
                if (at >= s.size()) return false;
                const char c = s[at++];
                if (c == q) break;
                if (c == '\n') return false;
                if (c != '\\') { out += c; continue; }
                if (at >= s.size()) return false;
                const char e = s[at++];
                switch (e) {
                    case 'n': out += '\n'; break;
                    case 't': out += '\t'; break;
                    case 'r': out += '\r'; break;
                    case 'a': out += '\a'; break;
                    case 'b': out += '\b'; break;
                    case 'f': out += '\f'; break;
                    case 'v': out += '\v'; break;
                    case 'x': {
                        int v = 0, n = 0;
                        while (n < 2 && at < s.size() && std::isxdigit(static_cast<unsigned char>(s[at]))) {
                            const char h = s[at++];
                            v = v * 16 + (h <= '9' ? h - '0' : (h | 0x20) - 'a' + 10);
                            ++n;
                        }
                        if (!n) return false;
                        out += static_cast<char>(v);
                        break;
                    }
                    default:
                        if (e >= '0' && e <= '7') {
                            int v = e - '0', n = 1;
                            while (n < 3 && at < s.size() && s[at] >= '0' && s[at] <= '7') { v = v * 8 + (s[at++] - '0'); ++n; }
                            out += static_cast<char>(v);
                        } else {
                            out += e;   // \" \' \\ \?
                        }
                }
            }
        }
    }

    bool fields(const std::string& prefix, int depth, std::vector<Leaf>& out, char close, std::map<std::string, int>* top) {
        if (depth > 16) return false;
        for (;;) {
            space();
            if (at >= s.size()) return close == 0;
            if (close && s[at] == close) { ++at; return true; }
            std::string field;
            if (!name(field)) return false;
            const std::string path = prefix.empty() ? field : prefix + "." + field;
            int occurrence = 0;
            if (top) occurrence = (*top)[field]++;
            space();
            const bool colon = at < s.size() && s[at] == ':';
            if (colon) { ++at; space(); }
            if (at < s.size() && (s[at] == '{' || s[at] == '<')) {
                const char c = s[at++] == '{' ? '}' : '>';
                const size_t first = out.size();
                if (!fields(path, depth + 1, out, c, nullptr)) return false;
                if (top) for (size_t i = first; i < out.size(); ++i) out[i].occurrence = occurrence;
                continue;
            }
            if (!colon) return false;
            if (at < s.size() && s[at] == '[') {   // a list of scalars: f: [1, 2]
                ++at;
                for (;;) {
                    space();
                    if (at < s.size() && s[at] == ']') { ++at; break; }
                    Leaf leaf{path, {}, occurrence};
                    if (!scalar(leaf.value)) return false;
                    out.push_back(std::move(leaf));
                }
                continue;
            }
            Leaf leaf{path, {}, occurrence};
            if (!scalar(leaf.value)) return false;
            out.push_back(std::move(leaf));
        }
    }

    bool scalar(std::string& out) {
        space();
        if (at < s.size() && (s[at] == '"' || s[at] == '\'')) return quoted(out);
        return name(out);
    }
};

}  // namespace

std::optional<std::vector<Leaf>> read(std::string_view text) {
    Reader r{text};
    std::vector<Leaf> out;
    std::map<std::string, int> top;
    if (!r.fields("", 0, out, 0, &top)) return std::nullopt;
    return out;
}

std::optional<std::string> first(const std::vector<Leaf>& leaves, std::string_view path) {
    for (const auto& l : leaves)
        if (l.path == path) return l.value;
    return std::nullopt;
}

}  // namespace ivx::bridge::text
