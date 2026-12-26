// Copyright 2026 the IVX authors. GPL-3.0-or-later (ivx-android-auto-plugin, LICENSE).
// A tone as 16-bit little-endian PCM, the form the engine passes the phone's audio on in. Media is 48 kHz stereo; guidance,
// system and telephony are 16 kHz mono, as Android Auto's own streams are.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace ivx::standin {

struct PcmFormat { int rate; int channels; };

PcmFormat formatOf(const std::string& stream);

// `seconds` of a sine at `hz`, at a quarter of full scale.
std::vector<int16_t> tone(double hz, double seconds, PcmFormat format);

} // namespace ivx::standin
