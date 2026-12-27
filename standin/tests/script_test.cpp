// Copyright 2026 the IVX authors. GPL-3.0-or-later.
#include <gtest/gtest.h>

#include "Script.hpp"

using namespace ivx::standin;

TEST(Script, StepsInOrderOfTime) {
    const auto p = parseScript("# c\n- {at: 1, do: end}\n\n- {at: 0.5, do: audio, stream: media, hz: 440}\n");
    ASSERT_EQ(p.fault, "");
    ASSERT_EQ(p.steps.size(), 2u);
    EXPECT_EQ(p.steps[0].what, "audio");
    EXPECT_DOUBLE_EQ(p.steps[0].number("hz", 0), 440);
    EXPECT_EQ(p.steps[1].what, "end");
}

TEST(Script, QuotedCommaStaysInTheValue) {
    const auto p = parseScript("- {do: status, channel: media, message: MediaPlaybackStatus, text: \"a, b\"}\n");
    ASSERT_EQ(p.fault, "");
    EXPECT_EQ(p.steps[0].arg("text"), "a, b");
}

TEST(Script, EscapedQuotesInAQuotedValue) {
    const auto p = parseScript("- {do: status, channel: media, message: MediaPlaybackMetadata, text: \"song: \\\"a, b\\\" x: \\\\\"}\n");
    ASSERT_EQ(p.fault, "");
    EXPECT_EQ(p.steps[0].arg("text"), "song: \"a, b\" x: \\");
}

// Controls: what the reader must refuse, with the line it is on.
TEST(Script, RefusesAnUnknownStep) { EXPECT_EQ(parseScript("- {do: fly}\n").fault, "line 1: no step \"fly\""); }
TEST(Script, RefusesAMissingKey) { EXPECT_EQ(parseScript("\n- {do: video}\n").fault, "line 2: \"video\" needs `file`"); }
TEST(Script, RefusesAnUnknownStream) { EXPECT_NE(parseScript("- {do: audio, stream: radio}\n").fault, ""); }
TEST(Script, RefusesNotAMapping) { EXPECT_NE(parseScript("do: end\n").fault, ""); }
TEST(Script, RefusesAnOpenQuote) { EXPECT_NE(parseScript("- {do: status, channel: media, message: \"x}\n").fault, ""); }
TEST(Script, RefusesAStatusTheEngineNeverSends) { EXPECT_NE(parseScript("- {do: status, channel: navigation, message: NavigationNextTurnEvent}\n").fault, ""); }
TEST(Script, RefusesAFocusRequestThePhoneCannotMake) { EXPECT_NE(parseScript("- {do: focus, kind: nav, request: AUDIO_FOCUS_GAIN}\n").fault, ""); }

// The phone listed and not connected, and a session ending by itself with the phone still listed (the bridge's AA-S04)
TEST(Script, TheListedPhoneAndTheDrop) {
    const auto p = parseScript("- {at: 0, do: listed}\n- {at: 1, do: drop}\n- {at: 0.5, do: session_start, early: true}\n");
    ASSERT_EQ(p.fault, "");
    ASSERT_EQ(p.steps.size(), 3u);
    EXPECT_EQ(p.steps[1].what, "session_start");
    EXPECT_EQ(p.steps[1].arg("early"), "true");
    EXPECT_EQ(p.steps[2].what, "drop");
}
