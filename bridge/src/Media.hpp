// Copyright 2026 the IVX authors. GPL-3.0-or-later (ivx-android-auto-plugin, LICENSE).
//
// The data plane, on GStreamer: the phone's H.264 decoded to frames, each role's sound as a PipeWire stream of its own,
// the microphone from PipeWire. The elements are parameters: on the host a software decoder and PipeWire's GStreamer
// elements; on the target its hardware decoder, which may give dmabuf.
#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#include "Session.hpp"

typedef struct _GstElement GstElement;

namespace ivx::bridge {

struct Frame {
    const uint8_t* data = nullptr;   // the picture in memory, when it is not dmabuf
    size_t size = 0;
    int dmabuf = -1;                 // the decoder's dmabuf, when it gives one (the target)
    size_t offset = 0;
    uint32_t width = 0, height = 0, stride = 0;
    std::string format;              // GStreamer's name of it: BGRx, NV12, ...
};

class Video {
public:
    using Sink = std::function<void(const Frame&)>;
    // decoder: the element after h264parse; convert: what follows it up to the frames' format
    Video(std::string decoder, std::string convert, Sink sink);
    ~Video();
    bool start(std::string& error);
    void push(const void* data, size_t size);   // one access unit, or the codec configuration; any thread
    void stop();
    uint64_t pushed() const { return pushed_; }
    uint64_t decoded() const { return decoded_; }

private:
    void pull();
    std::string decoder_, convert_;
    Sink sink_;
    GstElement* pipeline_ = nullptr;
    GstElement* src_ = nullptr;
    GstElement* appsink_ = nullptr;
    std::thread puller_;
    std::atomic<bool> running_{false};
    std::atomic<uint64_t> pushed_{0}, decoded_{0};
};

struct AudioFormat {
    int rate = 48000, channels = 2;
};
AudioFormat format_of(Role r);

class Audio {
public:
    using Microphone = std::function<void(const void*, size_t)>;
    // sink and source: pw-play and pw-record (a process of its own for each stream), or a GStreamer element (the tests)
    Audio(std::string sink, std::string source, Microphone mic);
    ~Audio();
    // which roles' streams exist and whether the microphone is open; the main thread, after each change
    void apply(const std::array<bool, 5>& open, bool microphone, const std::map<Role, std::string>& tokens);
    void push(Role r, const void* data, size_t size);   // the role's sound; dropped while its stream is closed
    void stop();   // every stream and the microphone closed, at the end; never waits for a start under way
    uint64_t dropped() const { return dropped_; }
    bool open(Role r) const;
    bool microphone() const;

private:
    struct Stream;
    struct Capture;
    std::string sink_, source_;
    Microphone mic_;
    mutable std::mutex mu_;
    // A role's stream starts on a thread of its own too: PipeWire's sink may wait in its start until the policy links it,
    // and the control plane and the engine's reader never wait for that (the bench, 27 December: a hung bridge, the
    // engine's ring full, the phone gone). Its sound is dropped until its start is done.
    std::array<std::shared_ptr<Stream>, 5> streams_;
    // The microphone runs on a thread of its own: PipeWire's source waits in its start until the graph links it, and
    // the control plane never waits for that. Closed, it sends nothing more at once; its thread ends when its start does.
    std::shared_ptr<Capture> capture_;
    std::atomic<uint64_t> dropped_{0};
};

}  // namespace ivx::bridge
