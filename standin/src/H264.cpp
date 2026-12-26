// Copyright 2026 the IVX authors. GPL-3.0-or-later (ivx-android-auto-plugin, LICENSE).
#include "H264.hpp"

#include <cstddef>

namespace ivx::standin {

// Where each NAL unit starts (its start code's first byte) and its payload's first byte.
struct Nal { size_t start, payload; };

static std::vector<Nal> nals(const std::vector<uint8_t>& s) {
    std::vector<Nal> out;
    for (size_t i = 0; i + 3 <= s.size();) {
        if (s[i] == 0 && s[i + 1] == 0 && s[i + 2] == 1) {
            const size_t start = (i > 0 && s[i - 1] == 0) ? i - 1 : i;
            out.push_back({start, i + 3});
            i += 3;
        } else {
            ++i;
        }
    }
    return out;
}

Clip splitAnnexB(const std::vector<uint8_t>& s) {
    Clip clip;
    const auto all = nals(s);
    std::vector<uint8_t> pending;  // non-picture units waiting for their picture
    for (size_t k = 0; k < all.size(); ++k) {
        const size_t end = k + 1 < all.size() ? all[k + 1].start : s.size();
        if (all[k].payload >= s.size()) break;
        const int type = s[all[k].payload] & 0x1f;
        std::vector<uint8_t> unit(s.begin() + static_cast<std::ptrdiff_t>(all[k].start), s.begin() + static_cast<std::ptrdiff_t>(end));
        if (type == 7 || type == 8) {          // SPS, PPS: the configuration, once
            if (clip.frames.empty()) clip.config.insert(clip.config.end(), unit.begin(), unit.end());
            else pending.insert(pending.end(), unit.begin(), unit.end());
        } else if (type == 1 || type == 5) {   // a picture's slice ends its access unit (one slice per picture here)
            pending.insert(pending.end(), unit.begin(), unit.end());
            clip.frames.push_back(std::move(pending));
            pending.clear();
        } else {                               // SEI, AUD and the like go with the next picture
            pending.insert(pending.end(), unit.begin(), unit.end());
        }
    }
    return clip;
}

} // namespace ivx::standin
