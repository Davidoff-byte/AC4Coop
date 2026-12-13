#pragma once
// DeadHold table (2026-12-13, docs/v2/evidence/dead-guards-2026-12-13.md). The ActionComponents of dead replicas whose
// engine-made action requests are refused, so the body's own Ground chart (it keeps running in the Human update
// sub_16FA7D0 while BhvGenericNPC is off) cannot put its idle 0x5BE5AA3E back over the relayed death action.
// Pure: no engine calls. The hook passes `ours` (the request came through our ActionComponent::SetTargetAction wrapper)
// and a validity callback (the body's handle still names the body); unit-tested in tests/test_deadhold.cpp.
#include <atomic>
#include <cstdint>

namespace v2::deadhold {

enum class Verdict { Pass, Block, Stale };

template <int N>
class Table {
public:
    // Owner thread only (a body's own update). false = no free slot or ac 0.
    bool Add(uintptr_t ac, uintptr_t ent, uint32_t handle) {
        if (!ac) return false;
        for (Slot& s : slots_)
            if (s.ac.load(std::memory_order_acquire) == ac) { s.ent.store(ent); s.handle.store(handle); return true; }
        for (Slot& s : slots_) {
            if (s.ac.load(std::memory_order_acquire)) continue;
            s.ent.store(ent); s.handle.store(handle); s.blocked.store(0); s.lastAlias.store(0);
            s.ac.store(ac, std::memory_order_release);   // published last: a reader that sees ac sees ent/handle
            count_.fetch_add(1, std::memory_order_acq_rel);
            return true;
        }
        return false;
    }
    bool Remove(uintptr_t ac) {
        if (!ac) return false;
        for (Slot& s : slots_) {
            uintptr_t want = ac;
            if (s.ac.compare_exchange_strong(want, 0, std::memory_order_acq_rel)) { count_.fetch_sub(1, std::memory_order_acq_rel); return true; }
        }
        return false;
    }
    void Clear() { for (Slot& s : slots_) { uintptr_t a = s.ac.load(); if (a) Remove(a); } }
    int  Count() const { return count_.load(std::memory_order_acquire); }

    // Any thread (the engine's action request funnel). Pass: not held, or our own request. Block: refuse it. Stale: the
    // body is gone (callback false): the slot is dropped and the request passes.
    template <class Valid>
    Verdict Decide(uintptr_t ac, uint32_t alias, bool ours, Valid valid) {
        if (ours || !ac || count_.load(std::memory_order_acquire) == 0) return Verdict::Pass;
        for (Slot& s : slots_) {
            if (s.ac.load(std::memory_order_acquire) != ac) continue;
            if (!valid(s.ent.load(), s.handle.load())) { Remove(ac); return Verdict::Stale; }
            s.blocked.fetch_add(1, std::memory_order_relaxed);
            s.lastAlias.store(alias, std::memory_order_relaxed);
            return Verdict::Block;
        }
        return Verdict::Pass;
    }
    // Owner thread: engine requests refused on this body so far, and the last alias refused (0 none).
    bool Blocked(uintptr_t ac, uint32_t& count, uint32_t& lastAlias) const {
        for (const Slot& s : slots_)
            if (ac && s.ac.load(std::memory_order_acquire) == ac) { count = s.blocked.load(); lastAlias = s.lastAlias.load(); return true; }
        return false;
    }

private:
    struct Slot {
        std::atomic<uintptr_t> ac{0}, ent{0};
        std::atomic<uint32_t>  handle{0}, blocked{0}, lastAlias{0};
    };
    Slot slots_[N];
    std::atomic<int> count_{0};
};

}  // namespace v2::deadhold
