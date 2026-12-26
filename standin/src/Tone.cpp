// Copyright 2026 the IVX authors. GPL-3.0-or-later (ivx-android-auto-plugin, LICENSE).
#include "Tone.hpp"

#include <cmath>

namespace ivx::standin {

PcmFormat formatOf(const std::string& stream) {
    if (stream == "media") return {48000, 2};
    return {16000, 1};
}

std::vector<int16_t> tone(double hz, double seconds, PcmFormat format) {
    const auto frames = static_cast<size_t>(seconds * format.rate);
    std::vector<int16_t> pcm(frames * static_cast<size_t>(format.channels));
    const double step = 2.0 * M_PI * hz / format.rate;
    for (size_t i = 0; i < frames; ++i) {
        const auto v = static_cast<int16_t>(std::lround(8191.0 * std::sin(step * static_cast<double>(i))));
        for (int c = 0; c < format.channels; ++c) pcm[i * static_cast<size_t>(format.channels) + static_cast<size_t>(c)] = v;
    }
    return pcm;
}

} // namespace ivx::standin
