// The manager's node state (ivx-prj-manager, IVX-PRJ-001 §3). Apache-2.0.
#pragma once

#include "Attach.h"
#include "impl/Bridge.hh"
#include "impl/Session.hh"

#include <cstdint>
#include <map>
#include <memory>
#include <string>

namespace system_android_auto {

// The audio service's node port, as this plugin holds it: one lease for each of the part's roles it asked for. The
// phone's call and its assistant are both the part's Call (audiod/README.md): the lease says which of the two holds it.
struct Held {
    uint64_t lease = 0;
    prj::Role role{};
    bool renewed = true;     // a Gain lease, renewed while held (it lives 30 s)
};

struct AudioClient;          // the node port's connection (AndroidAutoPlugin_handlers.cc)

struct AndroidAutoPluginState {
    std::string start;
    uint64_t revision = 1;
    uint64_t link = 0;                      // the bridge's connection the session was last told of
    std::unique_ptr<prj::Session> session;
    std::unique_ptr<prj::Bridge> bridge;
    std::unique_ptr<ivx::plugin::Attach> attach;
    std::shared_ptr<AudioClient> audio;     // none until the first ask, and again once the service went away
    std::map<std::string, Held> held;       // by the part's role: Music, Navigation, Call, System
    uint64_t decided = 0;                   // the last decision's revision: a lower one is old
};

}  // namespace system_android_auto
