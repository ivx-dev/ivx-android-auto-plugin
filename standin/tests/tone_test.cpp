// Copyright 2026 the IVX authors. GPL-3.0-or-later.
#include <gtest/gtest.h>

#include "Tone.hpp"

using namespace ivx::standin;

static int risingCrossings(const std::vector<int16_t>& pcm, int channels) {
    int n = 0;
    for (size_t i = static_cast<size_t>(channels); i < pcm.size(); i += static_cast<size_t>(channels))
        if (pcm[i - static_cast<size_t>(channels)] < 0 && pcm[i] >= 0) ++n;
    return n;
}

TEST(Tone, MediaIsStereo48k) {
    const auto f = formatOf("media");
    EXPECT_EQ(f.rate, 48000);
    EXPECT_EQ(f.channels, 2);
    EXPECT_EQ(tone(440, 1, f).size(), 96000u);
}

TEST(Tone, ItsFrequency) {
    const auto f = formatOf("guidance");
    EXPECT_NEAR(risingCrossings(tone(880, 1, f), 1), 880, 1);
}

// Control: another frequency gives another count, so the count measures the tone.
TEST(Tone, AnotherFrequencyAnotherCount) {
    const auto f = formatOf("telephony");
    EXPECT_NEAR(risingCrossings(tone(350, 1, f), 1), 350, 1);
    EXPECT_GT(std::abs(risingCrossings(tone(350, 1, f), 1) - 880), 100);
}
