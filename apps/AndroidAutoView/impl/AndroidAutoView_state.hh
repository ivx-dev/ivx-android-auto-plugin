#pragma once
#include "lib/AndroidAutoView_netgraph.hh"
#include "system/android_auto/android_auto.pb.h"

#include "View.h"

namespace system_android_auto {

struct AndroidAutoInView {
    using Ref = netgraph::AndroidAutoPluginRef;
    using State = system_android_auto_ProjectionState;
    using Tell = std::function<void(const State&)>;

    static std::optional<State> read(Ref& plugin);
    static QVariantMap map(const State& s);
    static std::optional<QVariantMap> act(Ref& plugin, const ivx::ViewCall& call, const Tell& tell);
};

struct AndroidAutoViewState {
    ivx::View<AndroidAutoInView> view;
};

}  // namespace system_android_auto
