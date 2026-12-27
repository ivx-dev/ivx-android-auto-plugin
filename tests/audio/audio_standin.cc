// A stand-in of the audio service for the manager's tests: audiod's own node port (@ivx_hmi//audiod/node, the same
// transport and messages as ivx-audiod at 0xd0495303) with a host that answers as the test says, instead of the policy.
// Apache-2.0.
//
// stdout, one line each: "listening", then every ask ("asked Request role=Call mode=Gain duration=0 lease=3", "asked
// Release lease=3", "asked Renew lease=3") and every decision told ("told Call Active Granted").
// stdin, one command a line:
//   answer ROLE grant|duck|deny|pending|refuse   how the next requests for ROLE are answered (grant: pending, then
//                                           granted; duck: pending, then granted ducked)
//   duck|pause|restore|lose ROLE            a decision on ROLE's lease, as another source would cause it
//   quit                                    the service goes away
#include "AudioNode.h"

#include <chrono>
#include <cstdio>
#include <iostream>
#include <map>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>

using namespace ivx::audio;

namespace {

std::mutex mu;   // the maps, the teller and stdout

void line(const std::string& s) {
    std::fputs((s + "\n").c_str(), stdout);
    std::fflush(stdout);
}

const char* mode_word(const std::optional<FocusMode>& m) {
    if (!m) return "none";
    switch (*m) {
        case FocusMode::Gain: return "Gain";
        case FocusMode::GainTransient: return "GainTransient";
        case FocusMode::GainTransientMayDuck: return "GainTransientMayDuck";
    }
    return "none";
}

struct Standin : AudioNode::Host {
    std::unique_ptr<AudioNode> node;
    std::map<uint32_t, std::unique_ptr<Teller>> tellers;
    std::map<std::string, std::string> answers;    // by role: grant, duck, deny, pending, refuse
    std::map<std::string, LeaseId> leases;          // by role: its last lease
    std::map<LeaseId, uint32_t> plugin_of;
    LeaseId next = 1;
    uint64_t revision = 0;

    void tell(LeaseId lease, LeaseState state, Notice notice, const std::string& role) {   // under mu
        const auto p = plugin_of.find(lease);
        if (p == plugin_of.end()) return;
        auto& t = tellers[p->second];
        if (!t || t->closed()) t = node->teller(p->second, [] {});
        if (!t) return;
        FocusEvent e;
        e.revision = ++revision;
        e.lease = lease;
        e.state = state;
        e.notice = notice;
        e.resume = notice == Notice::Restored;
        t->tell(e);
        line("told " + role + " " + name(state) + " " + name(notice));
    }

    std::optional<PluginAnswer> asked(const PluginAsk& a) override {
        std::lock_guard<std::mutex> lk(mu);
        PluginAnswer out;
        switch (a.what) {
            case PluginAsk::Request: {
                const std::string how = answers.count(a.role) ? answers[a.role] : "grant";
                if (how == "refuse") {
                    out.reason = Reason::UnknownStream;
                    out.state = LeaseState::Denied;
                    line("asked Request role=" + a.role + " mode=" + mode_word(a.mode) + " duration=" + std::to_string(a.duration) + " refused");
                    return out;
                }
                const LeaseId lease = next++;
                leases[a.role] = lease;
                plugin_of[lease] = a.plugin;
                out.lease = lease;
                out.state = how == "deny" ? LeaseState::Denied : LeaseState::Pending;
                if (how == "deny") out.reason = Reason::Denied;
                line("asked Request role=" + a.role + " mode=" + mode_word(a.mode) + " duration=" + std::to_string(a.duration) +
                     " service=" + a.service + " lease=" + std::to_string(lease));
                if (how == "grant" || how == "duck") {
                    const std::string role = a.role;
                    const Notice notice = how == "duck" ? Notice::LossTransientCanDuck : Notice::Granted;
                    std::thread([this, lease, role, notice] {
                        std::this_thread::sleep_for(std::chrono::milliseconds(20));
                        std::lock_guard<std::mutex> lk2(mu);
                        tell(lease, LeaseState::Active, notice, role);
                    }).detach();
                }
                return out;
            }
            case PluginAsk::Release: line("asked Release lease=" + std::to_string(a.lease)); return out;
            case PluginAsk::Renew: line("asked Renew lease=" + std::to_string(a.lease)); out.lease = a.lease; out.state = LeaseState::Active; return out;
            case PluginAsk::Report: line("asked Report role=" + a.role); return out;
            case PluginAsk::Route: line("asked Route role=" + a.role); return out;
        }
        return out;
    }
    Heard heard(uint64_t, uint64_t) override { return {}; }
    void gone(uint32_t plugin) override {
        std::lock_guard<std::mutex> lk(mu);
        line("gone " + std::to_string(plugin));
    }
};

}  // namespace

int main() {
    Standin s;
    std::string error;
    s.node = AudioNode::start(s, &error);
    if (!s.node) {
        std::fprintf(stderr, "audio_standin: %s\n", error.c_str());
        return 2;
    }
    line("listening");
    std::string text;
    while (std::getline(std::cin, text)) {
        std::istringstream in(text);
        std::string verb, role, how;
        in >> verb >> role >> how;
        if (verb == "quit") break;
        std::lock_guard<std::mutex> lk(mu);
        if (verb == "answer") { s.answers[role] = how; line("ok"); continue; }
        const auto l = s.leases.find(role);
        if (l == s.leases.end()) { line("no lease of " + role); continue; }
        if (verb == "duck") s.tell(l->second, LeaseState::Active, Notice::LossTransientCanDuck, role);
        else if (verb == "pause") s.tell(l->second, LeaseState::Suspended, Notice::LossTransient, role);
        else if (verb == "restore") s.tell(l->second, LeaseState::Active, Notice::Restored, role);
        else if (verb == "lose") s.tell(l->second, LeaseState::Revoked, Notice::Loss, role);
        line("ok");
    }
    std::_Exit(0);   // the node's threads end with the process: the service gone, as when audiod stops
}
