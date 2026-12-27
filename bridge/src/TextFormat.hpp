// Copyright 2026 the IVX authors. GPL-3.0-or-later (ivx-android-auto-plugin, LICENSE).
//
// The engine's status messages come in protobuf's text format, as ShortDebugString writes them (../engine/EVENTS.md,
// patch 0004). The bridge reads only named fields from them, by their path in the message, with the field names of the
// engine's .proto files (aap_protobuf/service/{navigationstatus,mediaplayback,phonestatus}). A reader of the format's
// grammar, not of the messages: nothing of protobuf is linked in.
#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ivx::bridge::text {

struct Leaf {
    std::string path;    // "steps.road.name": the fields' names from the message down, joined by dots
    std::string value;   // a string unescaped; a number, a name of an enum value or true/false as written
    int occurrence = 0;  // which element of the outermost repeated field it is in: 0, 1, ...
};

// The leaves in the order written; none if the text is not text format, or nests deeper than 16.
std::optional<std::vector<Leaf>> read(std::string_view text);

// The first leaf of a path, or none.
std::optional<std::string> first(const std::vector<Leaf>& leaves, std::string_view path);

}  // namespace ivx::bridge::text
