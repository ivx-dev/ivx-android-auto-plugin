// Copyright 2026 the IVX authors. GPL-3.0-or-later (ivx-android-auto-plugin, LICENSE).
#include "Sockets.hpp"

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>
#include <grp.h>

#include <cerrno>
#include <cstring>
#include <vector>

#include "Json.hpp"

namespace ivx::bridge {

Server::~Server() { close(); }

void Server::close() {
    drop();
    if (listen_ >= 0) {
        ::close(listen_);
        ::unlink(path_.c_str());
        listen_ = -1;
    }
}

bool Server::listen(std::string& error) {
    sockaddr_un a{};
    a.sun_family = AF_UNIX;
    if (path_.size() >= sizeof a.sun_path) { error = "socket path too long"; return false; }
    std::memcpy(a.sun_path, path_.c_str(), path_.size() + 1);
    listen_ = ::socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (listen_ < 0) { error = std::strerror(errno); return false; }
    ::unlink(path_.c_str());   // what a bridge before this one left
    const mode_t was = ::umask(0117);   // the plugin's own user and group alone (the system part sets them)
    const bool ok = ::bind(listen_, reinterpret_cast<sockaddr*>(&a), sizeof a) == 0 && ::listen(listen_, 2) == 0;
    ::umask(was);
    if (!ok) { error = std::strerror(errno); return false; }
    return true;
}

bool Server::accept() {
    const int fd = ::accept4(listen_, nullptr, nullptr, SOCK_CLOEXEC | SOCK_NONBLOCK);
    if (fd < 0) return false;
    if (!admitted(fd)) {   // closed at once: the peer that was there stays
        ::close(fd);
        ++refused_;
        return false;
    }
    std::lock_guard lk(send_mu_);
    const int old = peer_.exchange(fd);
    if (old >= 0) ::close(old);
    return true;
}

std::optional<std::string> Server::receive() {
    const int fd = peer_;
    if (fd < 0) return std::nullopt;
    std::vector<char> buf(64 * 1024 + 1);
    const ssize_t n = ::recv(fd, buf.data(), buf.size(), MSG_DONTWAIT | MSG_TRUNC);
    if (n == 0 || (n < 0 && errno != EAGAIN && errno != EINTR)) { drop(); return std::nullopt; }
    if (n < 0) return std::string();   // nothing after all
    if (static_cast<size_t>(n) > buf.size() - 1) return std::string("\x01");   // too long: not a message
    return std::string(buf.data(), static_cast<size_t>(n));
}

bool Server::send(const std::string& packet) {
    std::lock_guard lk(send_mu_);
    const int fd = peer_;
    if (fd < 0) return false;
    return ::send(fd, packet.data(), packet.size(), MSG_NOSIGNAL | MSG_DONTWAIT) == static_cast<ssize_t>(packet.size());
}

void Server::drop() {
    std::lock_guard lk(send_mu_);
    const int old = peer_.exchange(-1);
    if (old >= 0) ::close(old);
}

bool Frames::give(const std::string& name, std::string& error) {
    std::vector<char> buf(16384);
    struct group g{}, *found = nullptr;
    if (::getgrnam_r(name.c_str(), &g, buf.data(), buf.size(), &found) != 0 || !found) { error = "no group " + name; return false; }
    if (::chown(path_.c_str(), static_cast<uid_t>(-1), found->gr_gid) != 0 || ::chmod(path_.c_str(), 0660) != 0) {
        error = "the frame socket cannot be given to " + name + ": " + std::strerror(errno);
        return false;
    }
    return true;
}

bool Frames::admitted(int fd) {
    ucred c{};
    socklen_t n = sizeof c;
    return ::getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &c, &n) == 0 && n == sizeof c && c.uid == user_;
}

void Frames::offer(const Frame& f, uint32_t generation, bool show) {
    if (!show || generation == 0 || peer_ < 0) { ++dropped_; return; }
    int fd = f.dmabuf;
    bool own = false;
    if (fd < 0) {
        // The picture in a memfd of its own, sealed: the view reads it, nobody writes it after us
        fd = ::memfd_create("ivx-prj-frame", MFD_CLOEXEC | MFD_ALLOW_SEALING);
        if (fd < 0) { ++dropped_; return; }
        own = true;
        size_t done = 0;
        while (done < f.size) {
            const ssize_t w = ::write(fd, f.data + done, f.size - done);
            if (w <= 0) { ::close(fd); ++dropped_; return; }
            done += static_cast<size_t>(w);
        }
        ::fcntl(fd, F_ADD_SEALS, F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_WRITE | F_SEAL_SEAL);
    }
    // What the view shows of it (FRAMES.md): the video less its margins, when they fit the picture
    const bool cut = crop_w_ && crop_x_ + crop_w_ <= f.width && crop_y_ + crop_h_ <= f.height;
    const std::string header = json::Writer()
                                   .set("frame", static_cast<int64_t>(++sequence_))
                                   .set("generation", generation)
                                   .set("width", f.width)
                                   .set("height", f.height)
                                   .set("stride", f.stride)
                                   .set("format", f.format)
                                   .set("memory", own ? "memfd" : "dmabuf")
                                   .set("offset", static_cast<int64_t>(f.offset))
                                   .set("size", static_cast<int64_t>(f.size))
                                   .set("crop_x", cut ? crop_x_ : 0)
                                   .set("crop_y", cut ? crop_y_ : 0)
                                   .set("crop_width", cut ? crop_w_ : f.width)
                                   .set("crop_height", cut ? crop_h_ : f.height)
                                   .dump();
    iovec io{const_cast<char*>(header.data()), header.size()};
    alignas(cmsghdr) char control[CMSG_SPACE(sizeof(int))] = {};
    msghdr m{};
    m.msg_iov = &io;
    m.msg_iovlen = 1;
    m.msg_control = control;
    m.msg_controllen = sizeof control;
    cmsghdr* c = CMSG_FIRSTHDR(&m);
    c->cmsg_level = SOL_SOCKET;
    c->cmsg_type = SCM_RIGHTS;
    c->cmsg_len = CMSG_LEN(sizeof(int));
    std::memcpy(CMSG_DATA(c), &fd, sizeof fd);
    bool ok;
    {
        std::lock_guard lk(send_mu_);
        const int p = peer_;
        // A slow view loses frames, never the session: nothing waits for it
        ok = p >= 0 && ::sendmsg(p, &m, MSG_NOSIGNAL | MSG_DONTWAIT) == static_cast<ssize_t>(header.size());
    }
    if (own) ::close(fd);
    if (ok) ++sent_;
    else ++dropped_;
}

}  // namespace ivx::bridge
