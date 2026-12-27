// The manager's node state (ivx-prj-manager, IVX-PRJ-001 §3). Apache-2.0.
#pragma once

#include "Attach.h"
#include "impl/Bridge.hh"
#include "impl/Session.hh"

#include <cstdint>
#include <memory>
#include <string>

namespace system_android_auto {

struct AndroidAutoPluginState {
    std::string start;
    uint64_t revision = 1;
    uint64_t link = 0;                      // the bridge's connection the session was last told of
    std::unique_ptr<prj::Session> session;
    std::unique_ptr<prj::Bridge> bridge;
    std::unique_ptr<ivx::plugin::Attach> attach;
};

}  // namespace system_android_auto
