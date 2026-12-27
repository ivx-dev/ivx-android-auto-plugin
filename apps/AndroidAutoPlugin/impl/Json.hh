// One flat JSON object, as the bridge and the manager say it to each other (bridge/PROTOCOL.md): names to texts, numbers
// and true or false; nothing nested. Our own, Apache-2.0: it links nothing of the engine's.
#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>

namespace prj::json {

struct Value {
    enum class Kind { Text, Number, Bool } kind = Kind::Text;
    std::string text;
    double number = 0;
    bool flag = false;
};

class Object {
public:
    // nullopt when the text is not one flat object (a nested value, a list, a stray character, two of one name)
    static std::optional<Object> parse(const std::string& text);

    Object& set(const std::string& name, const std::string& text);
    Object& set(const std::string& name, const char* text) { return set(name, std::string(text)); }
    Object& set(const std::string& name, uint32_t number);
    Object& set(const std::string& name, bool flag);
    std::string dump() const;   // the names in order, no spaces

    bool has(const std::string& name) const { return values_.count(name) != 0; }
    // The value when it is there and of that kind; else the fallback
    std::string text(const std::string& name, const std::string& fallback = "") const;
    std::optional<uint32_t> number(const std::string& name) const;   // a whole number from 0 to 2^32-1 only
    std::optional<bool> flag(const std::string& name) const;

private:
    std::map<std::string, Value> values_;
};

}  // namespace prj::json
