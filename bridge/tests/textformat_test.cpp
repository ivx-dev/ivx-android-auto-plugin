// Copyright 2026 the IVX authors. GPL-3.0-or-later (ivx-android-auto-plugin, LICENSE).
#include <gtest/gtest.h>

#include "TextFormat.hpp"

using namespace ivx::bridge::text;

TEST(TextFormat, paths_occurrences_and_strings) {
    const auto t = read(R"(steps { maneuver { type: TURN_SLIGHT_RIGHT } road { name: "A \"quoted\" road\t\303\251" } } steps { road { name: 'Second' } } destinations { address: "x" })");
    ASSERT_TRUE(t);
    ASSERT_EQ(t->size(), 4u);
    EXPECT_EQ((*t)[0].path, "steps.maneuver.type");
    EXPECT_EQ((*t)[0].value, "TURN_SLIGHT_RIGHT");
    EXPECT_EQ((*t)[1].path, "steps.road.name");
    EXPECT_EQ((*t)[1].value, "A \"quoted\" road\t\xc3\xa9");
    EXPECT_EQ((*t)[1].occurrence, 0);
    EXPECT_EQ((*t)[2].value, "Second");
    EXPECT_EQ((*t)[2].occurrence, 1);
    EXPECT_EQ((*t)[3].occurrence, 0);
    EXPECT_EQ(first(*t, "steps.road.name"), "A \"quoted\" road\t\xc3\xa9");
    EXPECT_FALSE(first(*t, "nothing"));
}

TEST(TextFormat, scalars_and_lists) {
    const auto t = read("state: PLAYING playback_seconds: 12 shuffle: true ids: [1, 2, 3] neg: -4.5e3");
    ASSERT_TRUE(t);
    EXPECT_EQ(first(*t, "state"), "PLAYING");
    EXPECT_EQ(first(*t, "playback_seconds"), "12");
    EXPECT_EQ(first(*t, "shuffle"), "true");
    EXPECT_EQ(first(*t, "neg"), "-4.5e3");
    int ids = 0;
    for (const auto& l : *t) ids += l.path == "ids";
    EXPECT_EQ(ids, 3);
}

TEST(TextFormat, not_text_format) {
    EXPECT_FALSE(read("steps { road { name: \"open"));
    EXPECT_FALSE(read("a { b: 1"));
    EXPECT_FALSE(read("a: "));
    EXPECT_FALSE(read("{"));
    std::string deep;
    for (int i = 0; i < 20; ++i) deep += "a { ";
    EXPECT_FALSE(read(deep));
    EXPECT_TRUE(read(""));
}
