// The bridge's control socket (Bridge.hh). Apache-2.0.
#include "impl/Bridge.hh"

#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>

namespace prj {

namespace {
constexpr size_t kPacket = 64 * 1024;   // a message is far smaller (BRIDGE.md); a longer packet is cut and then not JSON
constexpr std::chrono::milliseconds kAgain{250};   // how soon a missing bridge is tried again
}

Bridge::Bridge(std::string path, std::function<void()> wake, std::chrono::milliseconds beat)
    : path_(std::move(path)), wake_(std::move(wake)), beat_(beat) {}

Bridge::~Bridge() {
    stop_ = true;
    if (thread_.joinable()) thread_.join();
    std::lock_guard<std::mutex> l(mutex_);
    if (fd_ >= 0) close(fd_);
}

void Bridge::start() { thread_ = std::thread([this] { run(); }); }

std::vector<Bridge::Item> Bridge::take() {
    std::lock_guard<std::mutex> l(mutex_);
    std::vector<Item> out;
    out.swap(items_);
    return out;
}

void Bridge::send(uint64_t link, const std::vector<std::string>& commands) {
    std::lock_guard<std::mutex> l(mutex_);
    if (fd_ < 0 || link != link_) return;
    for (const auto& c : commands) {
        // A full socket or a closed one: the reading side finds out and reports the connection gone
        if (::send(fd_, c.data(), c.size(), MSG_NOSIGNAL | MSG_DONTWAIT) < 0) break;
    }
}

void Bridge::run() {
    std::vector<char> buf(kPacket);
    auto last_beat = std::chrono::steady_clock::now();
    while (!stop_) {
        int fd;
        {
            std::lock_guard<std::mutex> l(mutex_);
            fd = fd_;
        }
        if (fd < 0) {
            const int s = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
            sockaddr_un a{};
            a.sun_family = AF_UNIX;
            bool up = false;
            if (s >= 0 && path_.size() < sizeof a.sun_path) {
                std::memcpy(a.sun_path, path_.c_str(), path_.size() + 1);
                up = connect(s, reinterpret_cast<sockaddr*>(&a), sizeof a) == 0;
            }
            if (up) {
                std::lock_guard<std::mutex> l(mutex_);
                fd_ = s;
                items_.push_back({Item::Kind::Up, ++link_, {}});
            } else {
                if (s >= 0) close(s);
                for (auto waited = std::chrono::milliseconds(0); waited < kAgain && !stop_; waited += beat_) {
                    std::this_thread::sleep_for(beat_);
                    wake_();   // the beat goes on without a bridge too
                }
                continue;
            }
            wake_();
            continue;
        }
        pollfd p{fd, POLLIN, 0};
        const int n = poll(&p, 1, int(beat_.count()));
        bool down = false;
        if (n > 0) {
            const ssize_t got = recv(fd, buf.data(), buf.size(), MSG_DONTWAIT);
            if (got > 0) {
                std::lock_guard<std::mutex> l(mutex_);
                items_.push_back({Item::Kind::Message, link_, std::string(buf.data(), size_t(got))});
            } else if (got == 0 || (errno != EAGAIN && errno != EINTR)) {
                down = true;
            }
        } else if (n < 0 && errno != EINTR) {
            down = true;
        }
        if (down) {
            std::lock_guard<std::mutex> l(mutex_);
            close(fd_);
            fd_ = -1;
            items_.push_back({Item::Kind::Down, link_, {}});
        }
        const auto now = std::chrono::steady_clock::now();
        if (n > 0 || down || now - last_beat >= beat_) {
            last_beat = now;
            wake_();
        }
    }
}

}  // namespace prj
