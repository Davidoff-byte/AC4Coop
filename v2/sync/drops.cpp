// sync/drops (drops.h). Engine facts checked in IDA 2026-12-10 (AC4BFSP.exe 1.08):
// - sub_1205B30 (supplies) and sub_1205E20 (survivors), thiscall on a 16-byte state whose +0xC is the GcLShip, are each
//   reached only from a one-jump thunk (sub_120FD30 / sub_120FD50). Each draws the engine's LCG (*0x04DD992C +4) against
//   a chance on the ship (+0xFC / +0x120) once the ship's attacker (sub_105B470 on +0x570) is the player (+0x5D0), then
//   calls its drop function: sub_1205A70 (0x01205BA3) / sub_1205D60 (0x01205ED6), each its only caller.
// - sub_1205A70 / sub_1205D60: ecx = the state, no stack args, aligned frame (53 8B DC 83 EC 08 83 E4 F0 ...); they read
//   only state+0xC (the GcLShip) and spawn from the ship's own data, so a 16-byte block with +0xC = our copy's GcLShip
//   makes the same drop here.
// The detours sit on the drop functions: a drop already made for that GcLShip and kind is skipped (the second roll of
// the same sink, or a relay after our own); a new one is made, recorded and queued for sending. Any thread (atomics);
// sending, the NetId mapping and the forced drops run on the game tick.
#include "drops.h"
#include "kinds.h"
#include "ships.h"
#include "../core/clock.h"
#include "../core/config.h"
#include "../core/hooks.h"
#include "../core/log.h"
#include "../core/tick.h"
#include "../net/net.h"

#include <atomic>
#include <cstring>

namespace v2::drops {
namespace {

constexpr int kDone = 64, kQ = 32;
constexpr uint64_t kForgetUs = 300000000;   // a ship's drops are remembered 5 min (a sink and its drops take < 1 min)
struct Done { std::atomic<uintptr_t> gcl{0}; std::atomic<uint8_t> kind{0}; std::atomic<uint64_t> tUs{0}; };
Done g_done[kDone];
std::atomic<uint32_t> g_donePos{0};
struct Q { std::atomic<uintptr_t> gcl{0}; std::atomic<uint8_t> kind{0}; };
Q g_q[kQ];
std::atomic<uint32_t> g_qHead{0}, g_qTail{0};
std::atomic<uint32_t> s_own{0}, s_skipped{0}, s_qFull{0};
uint32_t s_tx = 0, s_txNoId = 0, s_rx = 0, s_forced = 0, s_rxDup = 0, s_rxNoShip = 0;
thread_local bool t_forced = false;

using DropFn = int(__thiscall*)(void*);
DropFn g_orig[2] = {};

bool Seen(uintptr_t gcl, uint8_t kind, uint64_t now) {
    for (Done& d : g_done)
        if (d.gcl.load(std::memory_order_acquire) == gcl && d.kind.load(std::memory_order_relaxed) == kind &&
            now - d.tUs.load(std::memory_order_relaxed) < kForgetUs) return true;
    return false;
}
void Mark(uintptr_t gcl, uint8_t kind, uint64_t now) {
    Done& d = g_done[g_donePos.fetch_add(1, std::memory_order_relaxed) % kDone];
    d.gcl.store(0, std::memory_order_release);
    d.kind.store(kind, std::memory_order_relaxed); d.tUs.store(now, std::memory_order_relaxed);
    d.gcl.store(gcl, std::memory_order_release);
}

int Drop(uint8_t kind, void* state) {
    const uintptr_t gcl = state ? *(const uintptr_t*)((const uint8_t*)state + 0xC) : 0;
    const uint64_t now = clock::NowUs();
    if (gcl && Seen(gcl, kind, now)) { s_skipped.fetch_add(1, std::memory_order_relaxed); return 0; }
    if (gcl) Mark(gcl, kind, now);
    if (gcl && !t_forced) {
        s_own.fetch_add(1, std::memory_order_relaxed);
        const uint32_t h = g_qHead.load(std::memory_order_relaxed);
        if (h - g_qTail.load(std::memory_order_acquire) < kQ) {
            g_q[h % kQ].gcl.store(gcl, std::memory_order_relaxed); g_q[h % kQ].kind.store(kind, std::memory_order_relaxed);
            g_qHead.store(h + 1, std::memory_order_release);
        } else s_qFull.fetch_add(1, std::memory_order_relaxed);
    }
    return g_orig[kind](state);
}
int __fastcall MySupplies(void* state, void*) { return Drop(0, state); }
int __fastcall MySurvivors(void* state, void*) { return Drop(1, state); }

void OnDrop(const net::InEvent& in) {
    if (in.ev.type != wire::kSinkDrop || !Cfg().sinkDrops || in.ev.len < 1) return;
    const uint8_t kind = in.ev.data[0];
    if (kind > 1) return;
    ++s_rx;
    void* gcl = ships::LogicOfNetId(in.ev.netId);
    if (!gcl) { ++s_rxNoShip; LOGI("[Drops] peer %u: ship %08X dropped %s; no such ship here\n", in.peer, in.ev.netId, kind ? "survivors" : "supplies"); return; }
    if (Seen((uintptr_t)gcl, kind, clock::NowUs())) { ++s_rxDup; LOGI("[Drops] peer %u: ship %08X dropped %s; dropped here already\n", in.peer, in.ev.netId, kind ? "survivors" : "supplies"); return; }
    alignas(16) uint8_t block[16] = {};
    memcpy(block + 0xC, &gcl, 4);
    t_forced = true;
    (kind ? MySurvivors : MySupplies)(block, nullptr);
    t_forced = false;
    ++s_forced;
    LOGI("[Drops] peer %u: ship %08X dropped %s; forced here (GcLShip %p) host %llu us\n", in.peer, in.ev.netId, kind ? "survivors" : "supplies", gcl,
         (unsigned long long)net::HostNowUs());
}

uint64_t g_statsUs = 0;
void Tick(void*, uint64_t nowUs) {
    for (uint32_t t = g_qTail.load(std::memory_order_relaxed); t != g_qHead.load(std::memory_order_acquire); ++t) {
        void* gcl = (void*)g_q[t % kQ].gcl.load(std::memory_order_relaxed);
        const uint8_t kind = g_q[t % kQ].kind.load(std::memory_order_relaxed);
        g_qTail.store(t + 1, std::memory_order_release);
        const uint32_t id = ships::NetIdOfLogic(gcl);
        if (!id) { ++s_txNoId; LOGI("[Drops] our %s drop from GcLShip %p: no synced ship, not sent\n", kind ? "survivors" : "supplies", gcl); continue; }
        net::Event e; e.type = wire::kSinkDrop; e.netId = id; e.data[0] = kind; e.len = 1;
        const bool ok = net::PostEvent(net::kAllPeers, e);
        if (ok) ++s_tx;
        LOGI("[Drops] our %s drop from ship %08X sent %d host %llu us\n", kind ? "survivors" : "supplies", id, ok ? 1 : 0, (unsigned long long)net::HostNowUs());
    }
    if (nowUs - g_statsUs >= 5000000) {
        g_statsUs = nowUs;
        LOGI("[Stats] drops own=%u skipped=%u qFull=%u tx=%u txNoId=%u rx=%u forced=%u rxDup=%u rxNoShip=%u\n", s_own.load(), s_skipped.load(), s_qFull.load(),
             s_tx, s_txNoId, s_rx, s_forced, s_rxDup, s_rxNoShip);
    }
}

}  // namespace

void Init() {
    if (!Cfg().sinkDrops) return;
    static const uint8_t kPro[6] = { 0x53, 0x8B, 0xDC, 0x83, 0xEC, 0x08 };   // push ebx; mov ebx,esp; sub esp,8 (both)
    const bool a = hooks::FunctionHook("drops", "supplies 1205A70", 0x01205A70, kPro, sizeof(kPro), (void*)&MySupplies, (void**)&g_orig[0]);
    const bool b = a && hooks::FunctionHook("drops", "survivors 1205D60", 0x01205D60, kPro, sizeof(kPro), (void*)&MySurvivors, (void**)&g_orig[1]);
    if (!a || !b) { LOGE("[Drops] the drop hooks were refused (supplies %d survivors %d): off\n", a ? 1 : 0, b ? 1 : 0); return; }
    net::OnEventType(wire::kSinkDrop, &OnDrop);
    tick::Register("drops", 248, &Tick);
    LOGI("[Drops] on: a sinking ship's supply / survivor drop passed on one copy is made on the others, once per ship\n");
}

}  // namespace v2::drops
