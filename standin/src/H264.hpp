// Copyright 2026 the IVX authors. GPL-3.0-or-later (ivx-android-auto-plugin, LICENSE).
// An H.264 Annex B stream cut as the engine hands it on: first the codec configuration (SPS and PPS), then one access unit
// per frame (what precedes a picture's slice, and the slice).
#pragma once

#include <cstdint>
#include <vector>

namespace ivx::standin {

struct Clip {
    std::vector<uint8_t> config;               // SPS and PPS with their start codes
    std::vector<std::vector<uint8_t>> frames;  // access units with their start codes
};

Clip splitAnnexB(const std::vector<uint8_t>& stream);

} // namespace ivx::standin
