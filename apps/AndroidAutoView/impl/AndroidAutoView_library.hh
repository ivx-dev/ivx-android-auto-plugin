// What happens when IVI Core loads the android_auto's view and when it unloads it.
#pragma once

#include "ViewLink.h"

#define THEIA_CONSUMER_ID IVX_VIEW_NODE("android-auto")

namespace system_android_auto {

// `host` is Core's ViewLink. The node has its address and has not started.
inline void* node_loaded(AndroidAutoView& node, void* host) { return node.state().view.loaded(node, host); }

// The node has stopped: no handler runs any more.
inline void node_unloading(AndroidAutoView& node, void* /*user*/) { node.state().view.unloading(); }

}  // namespace system_android_auto
