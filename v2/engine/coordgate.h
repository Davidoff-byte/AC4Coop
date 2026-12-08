#pragma once
// Engine layer: the AI-coordinator gate (E4 run 1 crash 0x009FF6B0, docs/v2/design/eos-core.md "E4 run 1").
// The engine updates each gameplay coordinator from the job threads ("UpdateCoordinatorMultiThreaded" sub_59BD50, the
// single-threaded variant sub_59BCA0; registered in sub_6626C0 0x00662C48 / 0x00662C88) under the coordinator's own lock
// (sub_59BD50: sub_D587F0(this+0x16C)). A statechart (sub_A00FD0) has no lock of its own: it queues only when its busy
// count is > 0 on the same thread. Our death writes on a guard's own update thread (npc::Kill -> CSrvNPCHealth::SetLife
// 0x019FB4C0 -> sub_A014A0 death event; npc::Take/Release -> the behaviour component) reach the guard's coordinator's
// statechart without that lock. E4 run 1: the coordinator job (tid 0x3F24) read a list entry that pointed into the stack
// of tid 0xB9C, the thread that logged "replica dies as its owner" in the same millisecond.
// The gate is two counters (no lock is ever held while waiting):
//   - an owner Section (our NPC death / take / release step) enters only when no coordinator update is running, else it
//     backs off and the caller retries next frame;
//   - a coordinator update waits for owner sections already inside (microseconds), at most 2 ms, then runs anyway.
#include <cstdint>

namespace v2::engine::coordgate {

bool Install();   // the two coordinator hooks; false = refused (every Section then enters, as before)
bool Active();

class Section {
public:
    // waitUs 0: one try. > 0: retry (backed off, holding nothing) up to waitUs, then enter anyway (counted as forced):
    // for a caller that cannot defer to the next frame.
    explicit Section(uint32_t waitUs = 0);
    ~Section();
    explicit operator bool() const { return m_in; }
    Section(const Section&) = delete;
    Section& operator=(const Section&) = delete;
private:
    bool m_in;
    bool m_counted;
};

struct Stats {
    uint64_t entered, deferred, forced;               // owner sections in / backed off / entered after waitUs anyway
    uint64_t coordRuns, coordWaits, coordTimeouts;    // coordinator updates / that waited / that waited 2 ms and ran
    uint64_t nested;                                  // a coordinator update run inline inside an owner section (no wait)
    uint32_t waitMaxUs;
};
Stats Read();

}  // namespace v2::engine::coordgate
