// engine/naval (naval.h).
#include "naval.h"
#include "npc.h"
#include "ship.h"
#include "../core/hooks.h"
#include "../core/log.h"
#include "../core/mem.h"

#include <atomic>
#include <cstring>

namespace v2::engine::naval {
namespace {

using PostFn = void(__thiscall*)(void*, uint32_t, int);
uintptr_t g_origPost = 0;
std::atomic<uint32_t> g_partner[4];

bool NearPartner(void* gcl) {
    const uint32_t ent = mem::ReadOr<uint32_t>((uintptr_t)gcl + 0xA4, 0);
    float sp[3], sq[4];
    if (!ent || !ship::Pose((void*)(uintptr_t)ent, sp, sq)) return false;
    for (auto& a : g_partner) {
        const uint32_t p = a.load(std::memory_order_acquire);
        float pp[3], pq[4];
        if (!p || !ship::Pose((void*)(uintptr_t)p, pp, pq)) continue;
        const float dx = pp[0] - sp[0], dy = pp[1] - sp[1];
        if (dx * dx + dy * dy <= 1000000.0f) return true;   // the engine's own bound: 1000 m, x and y (0x120536C)
    }
    return false;
}

// replaces `call sub_A014A0` at 0x01205379: thiscall (ecx = the crippled ship's GcLShip), two stack args, retn 8
void __fastcall MyAutoSink(void* gcl, void*, uint32_t id, int a3) {
    if (gcl && NearPartner(gcl)) return;
    ((PostFn)g_origPost)(gcl, id, a3);
}

}  // namespace

bool InstallKeepCrippled() {
    static int s_state = 0;
    if (s_state) return s_state == 1;
    static const uint8_t kPre[5] = { 0x6A, 0x00, 0x52, 0x8B, 0xCE };   // push 0; push edx; mov ecx,esi (0x01205374)
    uint8_t got[5] = {};
    if (!mem::Read((const void*)(uintptr_t)0x01205374u, got, sizeof(got)) || memcmp(got, kPre, sizeof(kPre)) != 0) { s_state = 2; return false; }
    s_state = hooks::CallRedirect("naval", "crippled-ship far sink 0x01205379 (sub_1205280)", 0x01205379u, (void*)&MyAutoSink, &g_origPost) &&
              g_origPost == 0x00A014A0u ? 1 : 2;
    return s_state == 1;
}

void SetPartnerShip(int slot, void* ent) { if (slot >= 0 && slot < 4) g_partner[slot].store((uint32_t)(uintptr_t)ent, std::memory_order_release); }


namespace {
struct StateDesc { uint32_t flag, desc; uint16_t idx; };
const StateDesc kStates[] = { { kNormal, 0x028E9568u, 91 }, { kSunk, 0x028E95B8u, 93 }, { kSinking, 0x028E9618u, 94 },
                              { kCrippled, 0x028E96D0u, 95 }, { kBoarded, 0x028EA470u, 49 } };
bool g_statesOk = false;

bool CheckedShip(void* gcl, void* ent) {
    return gcl && ent && mem::Readable(gcl, 0x7C4) && mem::ReadOr<uint32_t>((uintptr_t)gcl, 0) == 0x026A34E8u &&
           mem::ReadOr<uint32_t>((uintptr_t)gcl + 0xA4, 0) == (uint32_t)(uintptr_t)ent && npc::Alive(ent);
}

bool Post(void* gcl, uint32_t eventGlobal) {
    const uint32_t id = mem::ReadOr<uint32_t>(eventGlobal, 0);
    if (!id) return false;   // the ids are assigned at run time (sub_11F20D0)
    using PostFn2 = void(__thiscall*)(void*, uint32_t, int);
    ((PostFn2)0x00A014A0u)(gcl, id, 0);
    return true;
}
}  // namespace

bool InitStates() {
    bool ok = true;
    for (const StateDesc& s : kStates) ok = ok && mem::ReadOr<uint16_t>(s.desc + 0x42, 0xFFFF) == s.idx;
    ok = ok && mem::ReadOr<uint16_t>(0x028EA4C8u + 0x42, 0xFFFF) == 48;
    g_statesOk = ok;
    return ok;
}

uint32_t States(void* gcl, void* ent) {
    if (!g_statesOk || !CheckedShip(gcl, ent)) return 0;
    const uint32_t bm = mem::ReadOr<uint32_t>((uintptr_t)gcl + 0x40, 0);
    if (!bm) return 0;
    uint32_t words[4] = {};
    if (!mem::Read((const void*)(uintptr_t)bm, words, sizeof(words))) return 0;
    uint32_t f = 0;
    for (const StateDesc& s : kStates) if (words[s.idx >> 5] & (1u << (s.idx & 31))) f |= s.flag;
    return f;
}

bool PostSink(void* gcl, void* ent) { return CheckedShip(gcl, ent) && Post(gcl, 0x04DEADE0u); }

// [Coop] ShipCripple: the hull setter sub_1225A10 posts *0x04DEAD5C (91 Normal -> 95 Incapacitated) when the hull falls to
// its cripple floor with a gating attacker (0x1225C28 / 0x1225C33); this posts the same event on the guest's bound hull.
bool PostCripple(void* gcl, void* ent) { return CheckedShip(gcl, ent) && Post(gcl, 0x04DEAD5Cu); }

bool PostBoard(void* gcl, void* ent, bool on) { return CheckedShip(gcl, ent) && Post(gcl, on ? 0x04DEAE0Cu : 0x04DEAE04u); }

namespace {
using NavFn = int(__thiscall*)(void*);
NavFn g_origNav = nullptr;
std::atomic<uint32_t> s_navNull{0};
int __fastcall MyNav(void* self, void*) {
    if (!self || !mem::ReadOr<uint32_t>((uintptr_t)self + 0xEC, 0)) { s_navNull.fetch_add(1, std::memory_order_relaxed); return 0; }
    return g_origNav(self);
}
}  // namespace

bool InstallNavNullGuard() {
    static const uint8_t kPro[10] = { 0x56, 0x8B, 0xF1, 0x57, 0x8B, 0xBE, 0xEC, 0x00, 0x00, 0x00 };   // push esi; mov esi,ecx; push edi; mov edi,[esi+0ECh]
    return hooks::FunctionHook("naval", "navigation signal handler 1A64AD0 (null +0xEC guard)", 0x01A64AD0, kPro, sizeof(kPro), (void*)&MyNav, (void**)&g_origNav);
}

uint32_t NavNullTaken() { return s_navNull.load(std::memory_order_relaxed); }

namespace {
using PropFn = void(__thiscall*)(void*);
PropFn g_origProp = nullptr;
std::atomic<uint32_t> s_propCleared{0};
void __fastcall MyProp(void* self, void*) {
    if (self && mem::ReadOr<uint32_t>((uintptr_t)self + 0x88, 0) == 4 && mem::Readable((void*)((uintptr_t)self + 0xB0), 4)) {
        *(volatile uint32_t*)((uintptr_t)self + 0xB0) = 0;   // sub_13EE710 resolves it again
        s_propCleared.fetch_add(1, std::memory_order_relaxed);
    }
    g_origProp(self);
}
}  // namespace

// The sibling: sub_13F8850 (only caller sub_1422350 0x01422392) reads the same cached +0xB0 component through sub_13EE710 in
// state 4 and calls sub_6CDE90(1) on it (0x013F88EC). b43ca37 S-sea-ai guest crash 0x00539D6E (2026-12-13, dump 27020, the
// release guard on): 00539D6E <- 0053EF8D <- 006CBEB6 (sub_6CBE00: sub_53ED50(*(*(comp+0x7C)+0x134))) <- 006CDE9E <- 013F88F1.
static PropFn g_origPropSet = nullptr;
static void __fastcall MyPropSet(void* self, void*) {
    if (self && mem::ReadOr<uint32_t>((uintptr_t)self + 0x88, 0) == 4 && mem::Readable((void*)((uintptr_t)self + 0xB0), 4)) {
        *(volatile uint32_t*)((uintptr_t)self + 0xB0) = 0;
        s_propCleared.fetch_add(1, std::memory_order_relaxed);
    }
    g_origPropSet(self);
}

bool InstallPropCacheGuard() {
    static const uint8_t kPro[7] = { 0x83, 0xB9, 0x88, 0x00, 0x00, 0x00, 0x04 };   // cmp dword ptr [ecx+88h], 4
    static const uint8_t kSetPro[6] = { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x5C };        // push ebp; mov ebp,esp; sub esp,5Ch
    const bool a = hooks::FunctionHook("naval", "prop release 13EE7A0 (cache refresh)", 0x013EE7A0, kPro, sizeof(kPro), (void*)&MyProp, (void**)&g_origProp);
    const bool b = hooks::FunctionHook("naval", "prop set 13F8850 (cache refresh)", 0x013F8850, kSetPro, sizeof(kSetPro), (void*)&MyPropSet,
                                       (void**)&g_origPropSet);
    return a && b;
}

uint32_t PropCacheCleared() { return s_propCleared.load(std::memory_order_relaxed); }

namespace {
struct Rem { float p[3]; uint64_t tUs; int before; bool viaReq; uint32_t ent; };
Rem g_rem[16]; int g_remN = 0;
int Bodies30(const float p[3]) { npc::Body b[64]; return npc::Bodies(p, 30.0f, b, 64); }
}  // namespace

void RemoveHull(void* ent, bool byRequest, const char* why, uint64_t nowUs) {
    if (ship::RemoveRequested(ent)) {   // [Coop] RemoveOnce: the engine (a travel's World sweep) already queued its removal
        LOGW("[Ship] remove %s hull %p skipped: its removal is already queued (RemoveOnce)\n", why, ent);
        return;
    }
    float p[3] = {}, q[4];
    const bool havePos = ship::Pose(ent, p, q);
    const int before = havePos ? Bodies30(p) : -1;
    const bool viaReq = byRequest && Despawn(ent);
    if (!viaReq) ship::Remove(ent);
    LOGI("[Ship] remove %s hull %p via %s at %.1f %.1f: bodies within 30 m %d\n", why, ent, viaReq ? "its request" : "World::RemoveEntity", p[0], p[1], before);
    if (havePos && g_remN < 16) g_rem[g_remN++] = Rem{ { p[0], p[1], p[2] }, nowUs, before, viaReq, (uint32_t)(uintptr_t)ent };
}

void ProbeTick(uint64_t nowUs) {
    for (int i = 0; i < g_remN; ) {
        Rem& r = g_rem[i];
        if (nowUs - r.tUs < 3000000) { ++i; continue; }
        LOGI("[Ship] removed hull %08X (via %s): bodies within 30 m %d before -> %d after 3 s\n", r.ent, r.viaReq ? "its request" : "World::RemoveEntity",
             r.before, Bodies30(r.p));
        g_rem[i] = g_rem[--g_remN];
    }
}

bool Despawn(void* ent) {
    if (!ent || !ship::IsShip(ent) || !npc::Alive(ent)) return false;
    const uint32_t w = mem::ReadOr<uint32_t>((uintptr_t)ent + 0xE8, 0);
    const uint32_t m = w ? mem::ReadOr<uint32_t>(w + 0x60, 0) : 0;
    if (!m) return false;
    using FindFn = uint32_t(__thiscall*)(void*, void*);
    using ReleaseFn = int(__thiscall*)(void*);
    const uint32_t req = ((FindFn)0x0048C770u)((void*)(uintptr_t)m, ent);
    if (!req) return false;
    ((ReleaseFn)0x0079BA20u)((void*)(uintptr_t)req);
    return true;
}

}  // namespace v2::engine::naval
