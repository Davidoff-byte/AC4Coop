#pragma once
// sdk::spawn feed: one ordered stream of every spawn that finished, whatever made it (NPC replica, AI ship, Jackdaw,
// puppet, world object). Pure code (no engine, no threads, no logging); unit-tested in tests/test_spawnfeed.cpp.
//
// A ring of the last kCap records. Each reader keeps its own cursor (the seq of the next record it wants; start at 0, which
// means the oldest record still held), so any number of modules can follow the stream without taking records from each
// other. A reader that falls more than kCap records behind skips to the oldest record still held and is told how many it
// lost; a new reader has lost nothing.
#include <cstdint>

namespace v2::sdk::spawn {

enum class Made : uint8_t { Npc = 1, Ship = 2, Jackdaw = 3, Puppet = 4, Object = 5 };
const char* MadeName(Made m);

struct Done {
    uint32_t  seq = 0;      // 1, 2, 3, ... in the order the spawns finished on this machine
    Made      made = Made::Npc;
    uint32_t  gen = 0;      // tick::WorldGen() when it finished (a newer generation means the body is gone)
    uint32_t  tag = 0;      // the requester's tag (NPC / ship / Jackdaw); 0 for puppets and objects
    uint32_t  cls = 0;      // ships: the built class; else 0
    uintptr_t ent = 0;      // the entity
    uint32_t  handle = 0;   // entity::HandleOf(ent) when it was noted (0 = not yet decodable, e.g. a puppet before its deferred
                            // AddEntity): hold it as entity::Ref{ (void*)ent, handle } and test Valid() before any engine call
};

class Feed {
public:
    static constexpr uint32_t kCap = 256;

    uint32_t Push(Done d) {                          // returns the record's seq
        d.seq = ++last_;
        ring_[d.seq % kCap] = d;
        ++byMade_[(uint8_t)d.made & 7];
        return d.seq;
    }
    // Copies records with seq >= *cursor, oldest first, at most cap; advances *cursor past them. *lost (optional): records
    // the reader missed because they were overwritten.
    int Read(uint32_t* cursor, Done* out, int cap, uint32_t* lost = nullptr) const {
        const uint32_t oldest = last_ >= kCap ? last_ - kCap + 1 : 1;
        // A new reader (cursor 0) starts at the oldest record still held and has lost nothing: it was not reading yet.
        uint32_t next = *cursor ? *cursor : oldest;
        if (lost) *lost = next < oldest ? oldest - next : 0;
        if (next < oldest) next = oldest;
        int n = 0;
        while (n < cap && next <= last_) out[n++] = ring_[next++ % kCap];
        *cursor = next;
        return n;
    }
    uint32_t Last() const { return last_; }          // seq of the newest record (0 = none yet)
    uint32_t Count(Made m) const { return byMade_[(uint8_t)m & 7]; }

private:
    Done     ring_[kCap] = {};
    uint32_t last_ = 0;
    uint32_t byMade_[8] = {};
};

inline const char* MadeName(Made m) {
    switch (m) {
        case Made::Npc: return "npc";
        case Made::Ship: return "ship";
        case Made::Jackdaw: return "jackdaw";
        case Made::Puppet: return "puppet";
        case Made::Object: return "object";
    }
    return "?";
}

}  // namespace v2::sdk::spawn
