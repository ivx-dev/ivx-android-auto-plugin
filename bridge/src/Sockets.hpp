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
#include <sys/types.h>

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
    uint64_t refused() const { return refused_; }   // peers closed at once, not admitted
    std::optional<std::string> receive();  // the peer is readable: a packet, or none when it has gone (closed here)
    bool send(const std::string& packet);  // false when the peer has gone or is full
    void drop();                           // closes the peer
    void close();                          // the peer and the listening socket, whose path goes

protected:
    virtual bool admitted(int /*fd*/) { return true; }
    std::atomic<uint64_t> refused_{0};
    std::string path_;
    int listen_ = -1;
    std::atomic<int> peer_{-1};
    std::mutex send_mu_;
};

// The frame socket: each frame as a JSON header with its memory (a sealed memfd, or the decoder's dmabuf) in SCM_RIGHTS.
class Frames : public Server {
public:
    using Server::Server;
    // The socket's group: the System UI's (ivx-projection), and no one else's; false when it cannot be given
    bool give(const std::string& group, std::string& error);
    // Only a peer of this user is taken (SO_PEERCRED): the System UI's. Within its unit, the pages' renderers are kept off
    // the filesystem by Chromium's sandbox (FRAMES.md)
    void only(uid_t user) { user_ = user; }
    // The part of each frame the view shows: the video less the margins declared to the phone; none: all of it
    void crop(uint32_t x, uint32_t y, uint32_t w, uint32_t h) { crop_x_ = x, crop_y_ = y, crop_w_ = w, crop_h_ = h; }
    // a decoded frame; sent when the session shows the picture (generation not 0), else dropped. The decoder's thread.
    void offer(const Frame& f, uint32_t generation, bool show);
    uint64_t sent() const { return sent_; }
    uint64_t dropped() const { return dropped_; }

private:
    bool admitted(int fd) override;
    uid_t user_ = 0;
    uint32_t crop_x_ = 0, crop_y_ = 0, crop_w_ = 0, crop_h_ = 0;
    std::atomic<uint64_t> sent_{0}, dropped_{0}, sequence_{0};
};

}  // namespace ivx::bridge
