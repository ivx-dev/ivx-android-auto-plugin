// Copyright 2026 the IVX authors. GPL-3.0-or-later (ivx-android-auto-plugin, LICENSE).
#include "Media.hpp"

#include <gst/allocators/gstdmabuf.h>
#include <gst/app/gstappsink.h>
#include <gst/app/gstappsrc.h>
#include <gst/gst.h>
#include <gst/video/video.h>

#include <fcntl.h>
#include <signal.h>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <unistd.h>

#include <chrono>
#include <cstring>
#include <thread>
#include <vector>

namespace ivx::bridge {

namespace {

GstElement* launch(const std::string& description, std::string& error) {
    GError* e = nullptr;
    GstElement* p = gst_parse_launch(description.c_str(), &e);
    if (e) {
        error = e->message;
        g_error_free(e);
        if (p) gst_object_unref(p);
        return nullptr;
    }
    return p;
}

GstElement* child(GstElement* pipeline, const char* name) { return gst_bin_get_by_name(GST_BIN(pipeline), name); }

}  // namespace

// ---- video ---------------------------------------------------------------------------------------------------------

Video::Video(std::string decoder, std::string convert, Sink sink)
    : decoder_(std::move(decoder)), convert_(std::move(convert)), sink_(std::move(sink)) {}

Video::~Video() { stop(); }

bool Video::start(std::string& error) {
    const std::string d = "appsrc name=src is-live=true do-timestamp=true format=time "
                          "caps=video/x-h264,stream-format=byte-stream,alignment=au ! h264parse ! " +
                          decoder_ + (convert_.empty() ? "" : " ! " + convert_) +
                          " ! appsink name=sink sync=false max-buffers=2 drop=true";
    pipeline_ = launch(d, error);
    if (!pipeline_) return false;
    src_ = child(pipeline_, "src");
    appsink_ = child(pipeline_, "sink");
    if (!src_ || !appsink_) { error = "the decoding pipeline has no src or sink"; return false; }
    g_object_set(src_, "max-bytes", static_cast<guint64>(8 << 20), "block", FALSE, nullptr);
    if (gst_element_set_state(pipeline_, GST_STATE_PLAYING) == GST_STATE_CHANGE_FAILURE) {
        error = "the decoding pipeline does not start";
        return false;
    }
    running_ = true;
    puller_ = std::thread([this] { pull(); });
    return true;
}

void Video::push(const void* data, size_t size) {
    if (!running_ || !size) return;
    GstBuffer* b = gst_buffer_new_allocate(nullptr, size, nullptr);
    gst_buffer_fill(b, 0, data, size);
    if (gst_app_src_push_buffer(GST_APP_SRC(src_), b) == GST_FLOW_OK) ++pushed_;
}

void Video::pull() {
    while (running_) {
        GstSample* s = gst_app_sink_try_pull_sample(GST_APP_SINK(appsink_), 100 * GST_MSECOND);
        if (!s) continue;
        GstBuffer* b = gst_sample_get_buffer(s);
        GstVideoInfo info;
        if (b && gst_video_info_from_caps(&info, gst_sample_get_caps(s))) {
            Frame f;
            f.width = GST_VIDEO_INFO_WIDTH(&info);
            f.height = GST_VIDEO_INFO_HEIGHT(&info);
            f.stride = GST_VIDEO_INFO_PLANE_STRIDE(&info, 0);
            f.format = gst_video_format_to_string(GST_VIDEO_INFO_FORMAT(&info));
            if (const GstVideoMeta* m = gst_buffer_get_video_meta(b)) f.stride = m->stride[0];
            GstMemory* mem = gst_buffer_n_memory(b) == 1 ? gst_buffer_peek_memory(b, 0) : nullptr;
            if (mem && gst_is_dmabuf_memory(mem)) {
                gsize offset = 0;
                f.size = gst_memory_get_sizes(mem, &offset, nullptr);
                f.offset = offset;
                f.dmabuf = gst_dmabuf_memory_get_fd(mem);
                ++decoded_;
                sink_(f);
            } else {
                GstMapInfo map;
                if (gst_buffer_map(b, &map, GST_MAP_READ)) {
                    f.data = map.data;
                    f.size = map.size;
                    ++decoded_;
                    sink_(f);
                    gst_buffer_unmap(b, &map);
                }
            }
        }
        gst_sample_unref(s);
    }
}

void Video::stop() {
    if (!pipeline_) return;
    running_ = false;
    if (puller_.joinable()) puller_.join();
    gst_element_set_state(pipeline_, GST_STATE_NULL);
    if (src_) gst_object_unref(src_);
    if (appsink_) gst_object_unref(appsink_);
    gst_object_unref(pipeline_);
    pipeline_ = src_ = appsink_ = nullptr;
}

// ---- sound ---------------------------------------------------------------------------------------------------------

AudioFormat format_of(Role r) {
    // As the bridge's configuration offers them to the phone (Session.cpp): media 48 kHz stereo, the others 16 kHz
    // mono. The assistant plays the phone's media stream (Session::media_audio_role).
    switch (r) {
        case Role::Media:
        case Role::Assistant: return {48000, 2};
        default: return {16000, 1};
    }
}

namespace {

// The audio service's roles (ivx-audiod): the phone's assistant is a Call, two-way with the echo canceller, as its call is
const char* media_role(Role r) {
    switch (r) {
        case Role::Media: return "Music";
        case Role::Guidance: return "Navigation";
        case Role::System: return "System";
        case Role::Call: return "Call";
        case Role::Assistant: return "Call";
    }
    return "Music";
}

// PipeWire's properties of a stream: its role for the policy (media.role), the bridge's own name of it, and the audio
// service's token when the manager gave one (ivx-hmi audio/README.md: stream binding)
void properties(GstElement* e, const char* role_word, const char* role, const std::string& token) {
    if (!e || !g_object_class_find_property(G_OBJECT_GET_CLASS(e), "stream-properties")) return;
    GstStructure* p = gst_structure_new("props", "media.role", G_TYPE_STRING, role, "application.name", G_TYPE_STRING, "ivx-prj-bridge",
                                        "node.name", G_TYPE_STRING, (std::string("ivx-prj-") + role_word).c_str(), "ivx.prj.role",
                                        G_TYPE_STRING, role_word, nullptr);
    if (!token.empty()) gst_structure_set(p, "ivx.aud.stream", G_TYPE_STRING, token.c_str(), nullptr);
    g_object_set(e, "stream-properties", p, nullptr);
    gst_structure_free(p);
}

// A stream of its own process (pw-play or pw-record, raw from or to a pipe): PipeWire's sink and source of GStreamer
// left the bridge's client hung at a stream's close, and the hung client kept the car's whole graph from running (the
// bench, 27 Dec: radio played, Android Auto started and stopped, no radio since). A process is closed by its end: the
// daemon sees its client gone, which never waits on the bridge (the bridge killed, the car's sound came back).
struct Proc {
    pid_t pid = -1;
    int fd = -1;
};

bool by_process(const std::string& element) {
    const auto ends = [&](const char* s) { const size_t n = std::strlen(s); return element.size() >= n && element.compare(element.size() - n, n, s) == 0; };
    return ends("pw-play") || ends("pw-record");
}

// SPA JSON of a stream's properties, as properties() sets them on GStreamer's element
std::string spa_properties(const char* role_word, const std::string& token) {
    std::string p = std::string("{ application.name = \"ivx-prj-bridge\" node.name = \"ivx-prj-") + role_word + "\" ivx.prj.role = \"" + role_word + "\"";
    if (!token.empty()) p += " ivx.aud.stream = \"" + token + "\"";
    return p + " }";
}

// The program with its argv, its stdin (play) or stdout (record) a pipe; the bridge keeps the other end, not blocking.
// It dies with the bridge (PR_SET_PDEATHSIG).
Proc spawn(const std::vector<std::string>& args, bool play) {
    int p[2];
    if (::pipe2(p, O_CLOEXEC) != 0) return {};
    std::vector<char*> argv;
    for (const auto& a : args) argv.push_back(const_cast<char*>(a.c_str()));
    argv.push_back(nullptr);
    const pid_t pid = ::fork();
    if (pid == 0) {   // only what is safe between fork and exec
        ::prctl(PR_SET_PDEATHSIG, SIGKILL);
        ::dup2(play ? p[0] : p[1], play ? 0 : 1);
        ::execvp(argv[0], argv.data());
        ::_exit(127);
    }
    ::close(play ? p[0] : p[1]);
    const int mine = play ? p[1] : p[0];
    if (pid < 0) { ::close(mine); return {}; }
    if (play) {
        ::fcntl(mine, F_SETFL, ::fcntl(mine, F_GETFL) | O_NONBLOCK);
        ::fcntl(mine, F_SETPIPE_SZ, 16384);   // a little sound waiting, never seconds of it
    }
    return {pid, mine};
}

// Ended off the caller's thread: asked to end, then killed if it has not within half a second, and reaped
void finish(Proc p) {
    if (p.fd >= 0) ::close(p.fd);
    if (p.pid <= 0) return;
    ::kill(p.pid, SIGTERM);
    std::thread([pid = p.pid] {
        for (int i = 0; i < 10; ++i) {
            if (::waitpid(pid, nullptr, WNOHANG) == pid) return;
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        ::kill(pid, SIGKILL);
        ::waitpid(pid, nullptr, 0);
    }).detach();
}

}  // namespace

struct Audio::Capture {
    std::atomic<bool> stop{false};
    std::atomic<pid_t> pid{-1};   // the microphone's process, by_process
};

struct Audio::Stream {
    GstElement* pipeline = nullptr;
    GstElement* src = nullptr;    // the role's appsrc
    Proc proc;                    // or its process
    std::atomic<bool> ready{false};   // its start is done: its sound is taken

    ~Stream() {
        finish(proc);
        if (pipeline) gst_element_set_state(pipeline, GST_STATE_NULL);
        if (src) gst_object_unref(src);
        if (pipeline) gst_object_unref(pipeline);
    }
};

Audio::Audio(std::string sink, std::string source, Microphone mic) : sink_(std::move(sink)), source_(std::move(source)), mic_(std::move(mic)) {}

Audio::~Audio() { stop(); }

void Audio::stop() {
    std::lock_guard lk(mu_);
    // A stream whose start is under way is held by its thread too, which ends it when the start returns: dropped here,
    // it is not waited for
    for (auto& s : streams_) s.reset();
    if (capture_) capture_->stop = true;
    capture_.reset();
}

void Audio::apply(const std::array<bool, 5>& open, bool microphone, const std::map<Role, std::string>& tokens) {
    std::lock_guard lk(mu_);
    for (const Role r : kRoles) {
        auto& s = streams_[static_cast<size_t>(r)];
        if (!open[static_cast<size_t>(r)]) {
            // Closed off this thread too: its state change to NULL may wait for PipeWire, and on the main loop it held the
            // bridge at the session's end, the phone unplugged and plugged in again never seen (the bench, 27 Dec)
            if (s) std::thread([gone = std::move(s)]() mutable { gone.reset(); }).detach();
            continue;
        }
        if (s) continue;
        const AudioFormat f = format_of(r);
        const auto t = tokens.find(r);
        const std::string token = t == tokens.end() ? std::string() : t->second;
        if (by_process(sink_)) {
            auto n = std::make_shared<Stream>();
            n->proc = spawn({sink_, "--raw", "--rate", std::to_string(f.rate), "--channels", std::to_string(f.channels), "--format", "s16",
                             "--media-role", media_role(r), "-P", spa_properties(word(r), token), "-"}, true);
            if (n->proc.pid <= 0) continue;
            n->ready = true;
            s = n;
            continue;
        }
        std::string error;
        // Never mixed here: each role is a stream of its own, and the audio service's policy places it (§6.4)
        const std::string d = "appsrc name=src is-live=true do-timestamp=true format=time caps=audio/x-raw,format=S16LE,layout=interleaved,rate=" +
                              std::to_string(f.rate) + ",channels=" + std::to_string(f.channels) +
                              " ! queue leaky=downstream max-size-time=200000000 max-size-buffers=0 max-size-bytes=0 ! audioconvert ! "
                              "audioresample ! " + sink_ + " name=out";
        auto n = std::make_shared<Stream>();
        n->pipeline = launch(d, error);
        if (!n->pipeline) continue;
        n->src = child(n->pipeline, "src");
        GstElement* out = child(n->pipeline, "out");
        properties(out, word(r), media_role(r), token);
        if (out) gst_object_unref(out);
        g_object_set(n->src, "max-bytes", static_cast<guint64>(1 << 20), "block", FALSE, nullptr);
        s = n;
        // Started off this thread; closed before its start is done, the thread holds the last of it and ends it
        std::thread([n] {
            gst_element_set_state(n->pipeline, GST_STATE_PLAYING);   // may wait for the graph's link
            n->ready = true;
        }).detach();
    }
    if (!microphone) {
        if (capture_) {
            capture_->stop = true;
            if (const pid_t pid = capture_->pid.load(); pid > 0) ::kill(pid, SIGTERM);   // its reader sees the end and reaps it
        }
        capture_.reset();
        return;
    }
    if (capture_) return;
    auto c = std::make_shared<Capture>();
    capture_ = c;
    if (by_process(source_)) {
        Proc p = spawn({source_, "--raw", "--rate", "16000", "--channels", "1", "--format", "s16", "--media-role", "Call", "-P",
                        spa_properties("microphone", {}), "-"}, false);
        if (p.pid <= 0) return;
        c->pid = p.pid;
        std::thread([c, p, mic = mic_] {
            std::vector<char> buf(3200);   // 100 ms
            for (;;) {
                const ssize_t n = ::read(p.fd, buf.data(), buf.size());
                if (n <= 0) break;
                if (!c->stop) mic(buf.data(), static_cast<size_t>(n));
            }
            finish(p);
        }).detach();
        return;
    }
    const std::string d = source_ + " name=in ! audioconvert ! audioresample ! audio/x-raw,format=S16LE,layout=interleaved,rate=16000,channels=1 ! "
                                    "appsink name=sink sync=false max-buffers=50 drop=true";
    std::thread([c, d, mic = mic_] {
        std::string error;
        GstElement* pipeline = launch(d, error);
        if (!pipeline) return;
        GstElement* sink = child(pipeline, "sink");
        GstElement* in = child(pipeline, "in");
        properties(in, "microphone", "Call", {});   // the call's and the assistant's, as their sound
        if (in) gst_object_unref(in);
        if (!c->stop) gst_element_set_state(pipeline, GST_STATE_PLAYING);   // may wait for the graph's link
        while (!c->stop) {
            GstSample* s = gst_app_sink_try_pull_sample(GST_APP_SINK(sink), 100 * GST_MSECOND);
            if (!s) continue;
            GstMapInfo map;
            GstBuffer* b = gst_sample_get_buffer(s);
            if (b && !c->stop && gst_buffer_map(b, &map, GST_MAP_READ)) {
                mic(map.data, map.size);
                gst_buffer_unmap(b, &map);
            }
            gst_sample_unref(s);
        }
        gst_element_set_state(pipeline, GST_STATE_NULL);
        gst_object_unref(sink);
        gst_object_unref(pipeline);
    }).detach();
}

void Audio::push(Role r, const void* data, size_t size) {
    std::lock_guard lk(mu_);
    auto& s = streams_[static_cast<size_t>(r)];
    if (!s || !s->ready || !size) { ++dropped_; return; }
    if (s->proc.fd >= 0) {   // not waited for: a full pipe loses the sound
        if (::write(s->proc.fd, data, size) != static_cast<ssize_t>(size)) ++dropped_;
        return;
    }
    if (!s->src) { ++dropped_; return; }
    GstBuffer* b = gst_buffer_new_allocate(nullptr, size, nullptr);
    gst_buffer_fill(b, 0, data, size);
    gst_app_src_push_buffer(GST_APP_SRC(s->src), b);
}

bool Audio::open(Role r) const {
    std::lock_guard lk(mu_);
    return streams_[static_cast<size_t>(r)] != nullptr;
}

bool Audio::microphone() const {
    std::lock_guard lk(mu_);
    return capture_ != nullptr;
}

}  // namespace ivx::bridge
