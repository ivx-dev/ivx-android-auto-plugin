// Copyright 2026 the IVX authors. GPL-3.0-or-later.
#include <gtest/gtest.h>

#include "H264.hpp"

using namespace ivx::standin;

static void nal(std::vector<uint8_t>& s, uint8_t header, int bytes) {
    s.insert(s.end(), {0, 0, 0, 1, header});
    for (int i = 0; i < bytes; ++i) s.push_back(0x55);
}

TEST(H264, ConfigThenOneUnitPerPicture) {
    std::vector<uint8_t> s;
    nal(s, 0x67, 8);  // SPS
    nal(s, 0x68, 4);  // PPS
    nal(s, 0x06, 3);  // SEI: goes with the next picture
    nal(s, 0x65, 20); // IDR slice
    nal(s, 0x41, 10); // slice
    nal(s, 0x41, 10); // slice
    const Clip c = splitAnnexB(s);
    EXPECT_EQ(c.config.size(), 5u + 8 + 5 + 4);
    ASSERT_EQ(c.frames.size(), 3u);
    EXPECT_EQ(c.frames[0].size(), 5u + 3 + 5 + 20);
    EXPECT_EQ(c.frames[2].size(), 5u + 10);
}

// Control: bytes with no start code are no clip at all.
TEST(H264, NoStartCodeNoFrames) {
    const Clip c = splitAnnexB(std::vector<uint8_t>(100, 0x55));
    EXPECT_TRUE(c.config.empty());
    EXPECT_TRUE(c.frames.empty());
}
