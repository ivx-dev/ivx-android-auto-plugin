// Copyright 2026 the IVX authors. GPL-3.0-or-later (ivx-android-auto-plugin, LICENSE).
//
// The bridge's two unix SOCK_SEQPACKET sockets, each with one peer at a time: the control socket (the manager,
// ../apps/AndroidAutoPlugin/BRIDGE.md) and the frame socket (the view, FRAMES.md). A new peer takes the old one's place.
#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>

#include "Media.hpp"

namespace ivx::bridge {

class Server {
public:
    explicit Server(std::string path) : path_(std::move(path)) {}
    ~Server();
    bool listen(std::string& error);
    int listening() const { return listen_; }
    int peer() const { return peer_; }
    bool accept();                         // the listening socket is readable: a new peer, true if taken
    std::optional<std::string> receive();  // the peer is readable: a packet, or none when it has gone (closed here)
    bool send(const std::string& packet);  // false when the peer has gone or is full
    void drop();                           // closes the peer

protected:
    std::string path_;
    int listen_ = -1;
    std::atomic<int> peer_{-1};
    std::mutex send_mu_;
};

// The frame socket: each frame as a JSON header with its memory (a sealed memfd, or the decoder's dmabuf) in SCM_RIGHTS.
class Frames : public Server {
public:
    using Server::Server;
    // a decoded frame; sent when the session shows the picture (generation not 0), else dropped. The decoder's thread.
    void offer(const Frame& f, uint32_t generation, bool show);
    uint64_t sent() const { return sent_; }
    uint64_t dropped() const { return dropped_; }

private:
    std::atomic<uint64_t> sent_{0}, dropped_{0}, sequence_{0};
};

}  // namespace ivx::bridge
