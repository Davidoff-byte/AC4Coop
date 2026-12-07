#include "assassin.h"
#include "../core/clock.h"
#include "../core/hooks.h"
#include "../core/mem.h"
#include "npc.h"

#include <atomic>
#include <cstring>

namespace v2::engine::assassin {
namespace {

constexpr uint32_t kVtIface94 = 0x026E7998u;               // HumanGround+0x74 (QueryInterface 0x01CB8EB0, id 94)
constexpr uint32_t kCanAssassinate = 0x01D5E370u, kDoAssassinate = 0x01D790F0u;   // its slots 0 and 1 (IDA 2026-12-01)

struct alignas(16) Situation { uint32_t w[12]; };          // AssassinationSituation, 0x30 bytes (ctor 0x01155700)

// The killer's interface 94, only when it is the ground context's (the in-air and other contexts have their own).
void* Iface94(void* ent) {
    const uintptr_t aic = ent ? mem::ReadOr<uintptr_t>((uintptr_t)ent + 0xE8, 0) : 0;
    const uintptr_t actor = aic ? mem::ReadOr<uintptr_t>(aic + 0x24, 0) : 0;   // sub_6F5FF0
    const uintptr_t vt = actor ? mem::Vtable((void*)actor) : 0;
    const uintptr_t getIface = vt ? mem::ReadOr<uintptr_t>(vt + 0x48, 0) : 0;   // the callers' vt+0x48 (0x014BE705)
    if (!getIface || getIface < 0x00401000u || getIface >= 0x02400000u) return nullptr;
    void* it = ((void*(__thiscall*)(void*, uint32_t))getIface)((void*)actor, 94);
    if (!it || mem::Vtable(it) != kVtIface94) return nullptr;
    if (mem::ReadOr<uint32_t>(kVtIface94, 0) != kCanAssassinate || mem::ReadOr<uint32_t>(kVtIface94 + 4, 0) != kDoAssassinate)
        return nullptr;   // the vtable we read in IDA, or nothing
    return it;
}

// sub_14BE2A0 0x014BE6B6..0x014BE6F3: a situation with the killer's and the victim's handles.
void MakeSituation(Situation& s, void* killer, void* victim) {
    ((void(__thiscall*)(void*))0x01155700)(&s);
    uint32_t tmp = 0;
    ((void*(__thiscall*)(void*, void*))0x004096F0)(&tmp, killer);
    ((void(__thiscall*)(void*, void*))0x0060EA40)(&s, &tmp);
    ((void(__thiscall*)(void*))0x016A8F70)(&tmp);
    ((void*(__thiscall*)(void*, void*))0x004096F0)(&tmp, victim);
    ((void(__thiscall*)(void*, void*))0x006283B0)(&s, &tmp);
    ((void(__thiscall*)(void*))0x016A8F70)(&tmp);
}

int32_t RequestVictim(Situation& s, void* killer, void* victim, Params& p) {
    return ((int32_t(__cdecl*)(void*, void*, void*, float*, float*, uint32_t*, uint32_t, uint32_t, float, uint32_t, uint32_t,
                               uint32_t, uint32_t))0x01411E80)(&s, killer, victim, p.a, p.b, &p.type, p.side, p.b8, p.f9, p.b10,
                                                                p.b11, 0, 0);
}

// ---- the watch (engine threads, R3: reads and atomics only) ------------------------------------------------------------
typedef int32_t(__cdecl* Req_t)(void*, void*, void*, float*, float*, uint32_t*, uint32_t, uint32_t, float, uint32_t, uint32_t,
                                uint32_t, uint32_t);
Req_t g_origReq = nullptr;
constexpr uint32_t kRing = 32;
struct Slot { std::atomic<uint32_t> seq{0}; Seen s; };
Slot g_ring[kRing];
std::atomic<uint32_t> g_head{0};
uint32_t g_tail = 0;   // tick only

int32_t __cdecl MyReq(void* sit, void* killer, void* victim, float* a, float* b, uint32_t* type, uint32_t side, uint32_t b8,
                      float f9, uint32_t b10, uint32_t b11, uint32_t a12, uint32_t a13) {
    const int32_t r = g_origReq(sit, killer, victim, a, b, type, side, b8, f9, b10, b11, a12, a13);
    const uint32_t i = g_head.fetch_add(1, std::memory_order_relaxed);
    Slot& sl = g_ring[i % kRing];
    Seen& o = sl.s;
    o.killer = killer; o.victim = victim; o.answer = r; o.us = clock::NowUs();
    if (!a || !mem::Read(a, o.p.a, sizeof(o.p.a))) memset(o.p.a, 0, sizeof(o.p.a));
    if (!b || !mem::Read(b, o.p.b, sizeof(o.p.b))) memset(o.p.b, 0, sizeof(o.p.b));
    o.p.type = type ? mem::ReadOr<uint32_t>((uintptr_t)type, 0) : 0;
    o.p.side = side; o.p.f9 = f9; o.p.b8 = (uint8_t)b8; o.p.b10 = (uint8_t)b10; o.p.b11 = (uint8_t)b11;
    sl.seq.store(i + 1, std::memory_order_release);
    return r;
}

}  // namespace

int Assassinate(void* killer, void* victim, Params& out, int32_t& answer, const Params* forced) {
    answer = 0;
    memset(&out, 0, sizeof(out));
    // S-assassin integration run 1 (2026-12-05, 7dd3205): the rig's target was a body the ownership scan had just found
    // freed; CanAssassinate read its stale father's matrix (read fault 0x01507E85, sub_1507E20 <- 0x01D5E370). Both
    // parties must be live entities (npc::Alive: pure reads) before any engine call.
    if (!killer || !victim || !npc::Alive(killer) || !npc::Alive(victim)) return 1;
    void* it = Iface94(killer);
    if (!it) return 2;
    Situation s;
    MakeSituation(s, killer, victim);
    alignas(16) float a[4] = {}, b[4] = {};
    uint32_t type = 0;
    const uint8_t can = (uint8_t)((uint32_t(__thiscall*)(void*, void*, uint32_t, float*, float*, uint32_t*, uint32_t, uint32_t,
                                                        uint32_t))kCanAssassinate)(it, &s, 0, a, b, &type, 0, 0, 0);
    int step = 3;
    if (can) {
        memcpy(out.a, a, sizeof(a)); memcpy(out.b, b, sizeof(b));
        out.type = type; out.side = 0; out.b8 = 0; out.f9 = 0.0f; out.b10 = 1; out.b11 = 0;
        // AssassinPairExact: the killer's copy's own inputs (its a/b/type pick the victim's variant there), so both copies
        // play the same paired death; CanAssassinate still has to say yes here (the geometry gate).
        if (forced) {
            memcpy(out.a, forced->a, sizeof(out.a)); memcpy(out.b, forced->b, sizeof(out.b));
            out.type = forced->type; out.side = forced->side; out.b8 = forced->b8; out.f9 = forced->f9;
        }
        answer = RequestVictim(s, killer, victim, out);
        if (answer == 1) {
            ((uint32_t(__thiscall*)(void*, void*, uint32_t, uint32_t, uint32_t))kDoAssassinate)(it, &s, out.type, 0, 0);
            step = 0;
        } else step = 4;
    }
    ((void(__thiscall*)(void*))0x0114A6A0)(&s);
    return step;
}

int Replay(void* killer, void* victim, const Params& p, int32_t& answer) {
    answer = 0;
    if (!killer || !victim || !npc::Alive(killer) || !npc::Alive(victim)) return 1;   // as Assassinate
    Situation s;
    MakeSituation(s, killer, victim);
    alignas(16) Params q = p;
    answer = RequestVictim(s, killer, victim, q);
    ((void(__thiscall*)(void*))0x0114A6A0)(&s);
    return answer == 1 ? 0 : 4;
}

bool KillerPath(void* killer, uint16_t out[6]) {
    for (int i = 0; i < 6; ++i) out[i] = 0xFFFF;
    if (!killer || !npc::Alive(killer)) return false;
    void* it = Iface94(killer);
    const uint32_t fsm = it ? mem::ReadOr<uint32_t>((uintptr_t)it + 0x2C, 0) : 0;
    const uint32_t path = fsm ? mem::ReadOr<uint32_t>(fsm + 0x118, 0) : 0;
    return path && mem::Read((const void*)(uintptr_t)path, out, 12);
}

bool InstallWatch() {
    static int s_done = -1;
    if (s_done >= 0) return s_done == 1;
    static const uint8_t kPrologue[6] = { 0x55, 0x8B, 0xEC, 0x51, 0x56, 0x57 };   // push ebp; mov ebp,esp; push ecx; push esi; push edi
    s_done = hooks::FunctionHook("assassin", "AssassinationRequest", 0x01411E80, kPrologue, sizeof(kPrologue), (void*)&MyReq,
                                 (void**)&g_origReq) ? 1 : 0;
    return s_done == 1;
}

int Drain(Seen* out, int cap) {
    int n = 0;
    while (n < cap) {
        Slot& sl = g_ring[g_tail % kRing];
        if (sl.seq.load(std::memory_order_acquire) != g_tail + 1) break;
        out[n++] = sl.s;
        ++g_tail;
    }
    // a writer far ahead (more than the ring in one tick): skip to it, the overwritten ones are lost
    const uint32_t head = g_head.load(std::memory_order_relaxed);
    if (head - g_tail > kRing) g_tail = head - kRing;
    return n;
}

}  // namespace v2::engine::assassin
