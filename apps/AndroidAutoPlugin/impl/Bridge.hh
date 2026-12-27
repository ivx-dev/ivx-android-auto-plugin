// The bridge's control socket, as the manager holds it (BRIDGE.md): a unix SOCK_SEQPACKET socket the bridge listens on,
// one JSON object per packet each way. A thread of its own connects, reads and wakes the node; the node takes what came
// in its own thread and writes the manager's commands. Apache-2.0: a socket and text, nothing of the engine's.
#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace prj {

class Bridge {
public:
    struct Item {
        enum class Kind { Up, Down, Message } kind;
        uint64_t link;         // which connection: one more at each
        std::string text;      // a message's packet
    };

    // `wake` is called from the socket's thread when there is something to take, and every `beat` besides (the node's
    // clock for the focus requests' wait)
    Bridge(std::string path, std::function<void()> wake, std::chrono::milliseconds beat = std::chrono::milliseconds(100));
    ~Bridge();
    void start();

    std::vector<Item> take();
    // The manager's commands, written only while `link` is the connection there (none of an earlier one's go to a later)
    void send(uint64_t link, const std::vector<std::string>& commands);

private:
    void run();

    const std::string path_;
    const std::function<void()> wake_;
    const std::chrono::milliseconds beat_;
    std::atomic<bool> stop_{false};
    std::thread thread_;
    std::mutex mutex_;          // what follows
    int fd_ = -1;
    uint64_t link_ = 0;
    std::vector<Item> items_;
};

}  // namespace prj
