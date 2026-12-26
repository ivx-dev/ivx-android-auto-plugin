// Copyright 2026 the IVX authors. GPL-3.0-or-later.
// The stand-in against a frontend side B in this test, over a shared memory of its own name: the configuration is answered,
// the audio focus request is answered, and the nav request is left unanswered. The control: that one must be answered by the
// 500 ms default, NAV_FOCUS_NATIVE, and the answered one must not.
#include <gtest/gtest.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <unistd.h>

#include <open_auto_transport/transport.hpp>
#include <duplex_shm_transport.hpp>

using buzz::wire::MsgType;

static std::string runfile(const char* rel) {
    const char* dir = std::getenv("TEST_SRCDIR");
    const char* ws = std::getenv("TEST_WORKSPACE");
    return std::string(dir ? dir : ".") + "/" + (ws ? ws : "_main") + "/" + rel;
}

TEST(Loopback, FocusAnsweredAndDefaulted) {
    const std::string name = "ivx_standin_test_" + std::to_string(::getpid());
    ::setenv("IVX_AA_TRANSPORT_NAME", name.c_str(), 1);
    const std::string script = std::string(std::getenv("TEST_TMPDIR")) + "/loop.yaml";
    std::ofstream(script) << "- {at: 0, do: wait_config, seconds: 5}\n"
                             "- {at: 0.1, do: session_start}\n"
                             "- {at: 0.2, do: focus, kind: audio, request: AUDIO_FOCUS_GAIN}\n"
                             "- {at: 0.3, do: focus, kind: nav, request: NAV_FOCUS_PROJECTED}\n"
                             "- {at: 1.0, do: status, channel: phone, message: PhoneStatus, text: x}\n"
                             "- {at: 1.1, do: audio, stream: telephony, hz: 350, seconds: 0.2}\n"
                             "- {at: 1.6, do: end}\n";
    FILE* engine = ::popen((runfile("standin") + " " + script).c_str(), "r");
    ASSERT_NE(engine, nullptr);

    std::mutex mu;
    std::map<MsgType, int> got;
    buzz::autoapp::Transport::Transport b;
    b.setHandler([](uint64_t, const void*, size_t) {});
    for (auto t : {MsgType::CONTROL, MsgType::STATUS, MsgType::TELEPHONY_AUDIO, MsgType::FOCUS_REQUEST, MsgType::CONFIGURATION})
        b.addTypeHandler(t, [&, t](uint64_t, const void* d, size_t n) {
            std::lock_guard lk(mu);
            ++got[t];
            const std::string s(static_cast<const char*>(d), n);
            if (t == MsgType::CONFIGURATION) b.send(MsgType::CONFIGURATION, 0, "{}", 2);
            if (t == MsgType::FOCUS_REQUEST && s.find("\"audio\"") != std::string::npos) {
                const auto id = s.substr(s.find(':') + 1, s.find(',') - s.find(':') - 1);
                const std::string r = "{\"id\":" + id + ",\"state\":\"AUDIO_FOCUS_STATE_GAIN\"}";
                b.send(MsgType::FOCUS_REPLY, 0, r.data(), r.size());
            }
        });
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    ASSERT_TRUE(b.startAsB(std::chrono::milliseconds(5000)));

    std::string out;
    char line[4096];
    while (std::fgets(line, sizeof line, engine)) out += line;
    EXPECT_EQ(::pclose(engine), 0) << out;
    b.stop();
    duplex_shm_transport::ShmFixedSlotDuplexTransport::remove(name);  // side A leaves it, as the engine does

    EXPECT_NE(out.find("\"event\":\"configuration_received\""), std::string::npos) << out;
    EXPECT_NE(out.find("\"event\":\"focus_reply\""), std::string::npos) << out;
    EXPECT_NE(out.find("\"answer\":\"NAV_FOCUS_NATIVE\""), std::string::npos) << out;      // the control
    EXPECT_EQ(out.find("\"answer\":\"AUDIO_FOCUS_STATE_LOSS\""), std::string::npos) << out; // answered, so no default
    std::lock_guard lk(mu);
    EXPECT_EQ(got[MsgType::FOCUS_REQUEST], 2);
    EXPECT_EQ(got[MsgType::STATUS], 1);
    EXPECT_GE(got[MsgType::TELEPHONY_AUDIO], 9);  // 0.2 s in 20 ms chunks
    EXPECT_GE(got[MsgType::CONTROL], 1);
}
