#include "fight.h"
#include "../core/clock.h"
#include "../core/hooks.h"
#include "../core/mem.h"

#include <atomic>

namespace v2::engine::fight {
namespace {

constexpr uint32_t kVtFde = 0x02700720;   // FightDamageEvent (v1 player_damage_probe.cpp:41)
constexpr uint32_t kVtTemplate = 0x026E4798;   // broadcast template (sub_FA3300; its vt[9] is 0x0064A080 too, IDA 2026-11-29)

struct Slot {
    std::atomic<uintptr_t> body{0};
    std::atomic<uint32_t>  fde{0}, hits{0}, nAtt{0}, loud{0}, loudFlags{0};
    std::atomic<uint64_t>  firstUs{0};
    std::atomic<uintptr_t> att[16];
};
Slot g_slot[kSlots];

typedef int(__fastcall* Vt9_t)(void* ev, void* edx, void* recv);
Vt9_t g_orig = nullptr;

std::atomic<bool>     g_deadGuard{false};
std::atomic<uint32_t> g_deadRecv{0};

bool LooksLive(void* recv) {   // fight.h SetDeadReceiverGuard: pure reads
    uint32_t vt = 0, comps = 0;
    if (!mem::Read((uintptr_t)recv, &vt) || vt < 0x01E3A000u || vt >= 0x0527E000u) return false;   // the exe past .text
    return mem::Read((uintptr_t)recv + 0x60, &comps) && comps != 0;
}

// Engine threads (R3): pure reads, atomics, no engine call, no log.
int __fastcall MyVt9(void* ev, void* edx, void* recv) {
    if (recv && g_deadGuard.load(std::memory_order_relaxed) && !LooksLive(recv)) {
        g_deadRecv.fetch_add(1, std::memory_order_relaxed);
        return 0;
    }
    const int r = g_orig(ev, edx, recv);
    if (!recv) return r;
    for (Slot& s : g_slot) {
        if ((uintptr_t)recv != s.body.load(std::memory_order_relaxed)) continue;
        const uint32_t vt = mem::Vtable(ev);
        if (vt == kVtTemplate) {   // a pistol shot: templates 48 then 49 posted to the shooter's own entity (v1 player-stimuli)
            uint32_t id = 0;
            if (mem::Read((uintptr_t)ev + 0x10, &id) && id == 48) {
                uint16_t fl = 0;   // the template's u16 +0x14: sub_1340E60 copies its bits 0x200 and 0x80 into the broadcast
                if (mem::Read((uintptr_t)ev + 0x14, &fl)) s.loudFlags.store(0x10000u | fl, std::memory_order_relaxed);
                s.loud.fetch_add(1, std::memory_order_relaxed);
            }
            return r;
        }
        if (vt != kVtFde) return r;
        s.fde.fetch_add(1, std::memory_order_relaxed);
        uint64_t zero = 0;
        s.firstUs.compare_exchange_strong(zero, clock::NowUs(), std::memory_order_relaxed);
        uint32_t phase = 0, h = 0, hw2 = 0, att = 0;
        if (!mem::Read((uintptr_t)ev + 0x54, &phase) || phase != 1) return r;
        s.hits.fetch_add(1, std::memory_order_relaxed);
        if (mem::Read((uintptr_t)ev + 0x58, &h) && h && mem::Read(h + 8, &hw2) && (int32_t)hw2 < 0 && mem::Read(h, &att) && att) {
            const uint32_t n = s.nAtt.load(std::memory_order_relaxed);
            for (uint32_t i = 0; i < n && i < 16; ++i) if (s.att[i].load(std::memory_order_relaxed) == att) return r;
            if (n < 16) { s.att[n].store(att, std::memory_order_relaxed); s.nAtt.store(n + 1, std::memory_order_relaxed); }
        }
        return r;
    }
    return r;
}

}  // namespace

bool InstallHitWatch() {
    static int s_done = -1;
    if (s_done >= 0) return s_done == 1;
    static const uint8_t kPrologue[6] = { 0x55, 0x8B, 0xEC, 0x8B, 0x4D, 0x08 };   // push ebp; mov ebp,esp; mov ecx,[ebp+8]
    s_done = hooks::FunctionHook("fight", "EventListenerFor", 0x0064A080, kPrologue, sizeof(kPrologue), (void*)&MyVt9,
                                 (void**)&g_orig) ? 1 : 0;
    return s_done == 1;
}

void SetDeadReceiverGuard(bool on) { g_deadGuard.store(on, std::memory_order_relaxed); }
uint32_t DeadReceivers() { return g_deadRecv.load(std::memory_order_relaxed); }

void Watch(int slot, void* body) {
    if (slot >= 0 && slot < kSlots) g_slot[slot].body.store((uintptr_t)body, std::memory_order_relaxed);
}

HitCounts Counts(int slot) {
    if (slot < 0 || slot >= kSlots) return HitCounts{};
    const Slot& s = g_slot[slot];
    return HitCounts{ s.fde.load(), s.hits.load(), s.nAtt.load(), s.firstUs.load(), s.loud.load(), s.loudFlags.load() };
}

void ArmFirst(int slot) { if (slot >= 0 && slot < kSlots) g_slot[slot].firstUs.store(0, std::memory_order_relaxed); }
void* LastAttacker(int slot) {
    if (slot < 0 || slot >= kSlots) return nullptr;
    const uint32_t n = g_slot[slot].nAtt.load(std::memory_order_relaxed);
    return n ? (void*)g_slot[slot].att[(n > 16 ? 16 : n) - 1].load(std::memory_order_relaxed) : nullptr;
}

// ---- fight state machine -------------------------------------------------------------------------------------------
namespace {
uintptr_t HumanGround(void* human) {
    uint32_t hg = 0;
    if (!human || !mem::Read((uintptr_t)human + 0x720, &hg) || !hg) return 0;
    return mem::Vtable((void*)(uintptr_t)hg) == 0x026E8AE8u && mem::ReadOr<uint32_t>(hg + 0x10, 0) == 0x026E7DC0u ? hg : 0;
}
uint32_t Slot(int slot) { return mem::ReadOr<uint32_t>(0x026E7DC0u + 4u * (uint32_t)slot, 0); }
// The target's own handle, only when it decodes back to the target (as engine/stim OwnHandle).
uint32_t OwnHandle(void* ent) {
    uint32_t h = 0;
    if (!ent || !mem::Read((uintptr_t)ent + 0xC8, &h) || !h) return 0;
    return mem::HandleObject((const void*)(uintptr_t)h) == ent ? h : 0;
}
}  // namespace

int Diagnose(void* human, void* target, uint32_t out[6]) {
    // S-combat run 4: every apply failed with the path unreadable; say which read it is.
    for (int i = 0; i < 6; ++i) out[i] = 0;
    if (!human || !mem::Read((uintptr_t)human + 0x720, &out[0]) || !out[0]) return 1;   // no HumanGround pointer
    out[1] = mem::Vtable((void*)(uintptr_t)out[0]);
    out[2] = mem::ReadOr<uint32_t>(out[0] + 0x10, 0);
    if (out[1] != 0x026E8AE8u || out[2] != 0x026E7DC0u) return 2;                     // another type at +0x720
    if (!mem::Read(out[0] + 0xA0, &out[3]) || !out[3]) return 3;                       // no FSM
    if (!mem::Read(out[3] + 0x118, &out[4]) || !out[4]) return 4;                      // no path
    out[5] = OwnHandle(target);
    if (target && !out[5]) return 5;                                                   // the target's handle
    return 0;
}

bool Path(void* human, uint16_t out[6]) {
    const uintptr_t hg = HumanGround(human);
    uint32_t fsm = 0, p = 0;
    return hg && mem::Read(hg + 0xA0, &fsm) && fsm && mem::Read(fsm + 0x118, &p) && p && mem::Read((const void*)(uintptr_t)p, out, 12);
}

void* FocusTarget(void* human) {
    const uintptr_t hg = HumanGround(human);
    uint32_t fsm = 0, fightObj = 0, h = 0;
    if (!hg || !mem::Read(hg + 0xA0, &fsm) || !fsm || !mem::Read(fsm + 0x74, &fightObj) || !fightObj ||
        !mem::Read(fightObj + 0x1C8, &h) || !h || h == 0x04DD5F8Cu)   // 0x04DD5F8C = the engine's empty handle container
        return nullptr;
    return mem::HandleObject((const void*)(uintptr_t)h);
}

bool EnterFight(void* human, void* target) {
    const uintptr_t hg = HumanGround(human);
    uint32_t h = OwnHandle(target);
    if (!hg || !h) return false;
    void* ig = (void*)(hg + 0x10);
    const uint32_t can = Slot(75), dof = Slot(76);
    if (can != 0x01D269F0u || dof != 0x01D79A50u) return false;   // the vtable we read in IDA, or nothing
    if (!(((uint32_t(__thiscall*)(void*, const uint32_t*))can)(ig, &h) & 0xFF)) return false;
    ((uint32_t(__thiscall*)(void*, const uint32_t*))dof)(ig, &h);
    return true;
}

uint32_t Combo(void* human, void* target) {
    const uintptr_t hg = HumanGround(human);
    if (!hg || !target || Slot(160) != 0x01D505E0u) return 0;
    return ((uint32_t(__thiscall*)(void*, void*, uint32_t, uint32_t, uint32_t))0x01D505E0u)((void*)(hg + 0x10), target, 1, 0, 0);
}

bool ExitFight(void* human) {
    const uintptr_t hg = HumanGround(human);
    if (!hg) return false;
    const uint32_t can = Slot(112), dof = Slot(113);
    if (can != 0x01D26B10u || dof != 0x01D79C30u) return false;
    void* ig = (void*)(hg + 0x10);
    if (!(((uint32_t(__thiscall*)(void*, uint32_t))can)(ig, 0) & 0xFF)) return false;   // ExitFightType_Normal
    ((uint32_t(__thiscall*)(void*, uint32_t))dof)(ig, 0);
    return true;
}

}  // namespace v2::engine::fight

namespace v2::engine::fight {

bool StartFightFM(void* a, void* b) {
    if (!a || !b) return false;
    const uintptr_t wa = mem::ReadOr<uintptr_t>((uintptr_t)a + 0x5C, 0), wb = mem::ReadOr<uintptr_t>((uintptr_t)b + 0x5C, 0);
    if (!wa || !wb) return false;
    const uintptr_t fm = mem::ReadOr<uintptr_t>(wa + 0x8DC, 0);
    if (!fm) return false;
    ((int(__thiscall*)(void*, void*, void*))0x01625590)((void*)fm, a, b);
    return true;
}

bool FmState(void* fighter, void* other, FmInfo& o) {
    o = FmInfo{};
    if (!fighter) return false;
    const uintptr_t w = mem::ReadOr<uintptr_t>((uintptr_t)fighter + 0x5C, 0);
    o.fm = w ? mem::ReadOr<uint32_t>(w + 0x8DC, 0) : 0;
    if (o.fm) o.fmTarget = mem::ReadOr<uint32_t>(o.fm + 0x304, 0);
    auto recOf = [](void* e) -> uint32_t {
        const uintptr_t aic = e ? mem::ReadOr<uintptr_t>((uintptr_t)e + 0xE8, 0) : 0;
        return aic ? mem::ReadOr<uint32_t>(aic + 0x98, 0) : 0;
    };
    o.rec = recOf(fighter);
    if (o.rec) {
        o.status = mem::ReadOr<uint32_t>(o.rec + 0x2C, 0);
        o.recTarget = mem::ReadOr<uint32_t>(o.rec + 0x40, 0);
        o.token = mem::ReadOr<uint8_t>(o.rec + 0x370, 0);
    }
    o.otherRec = recOf(other);
    return o.fm != 0;
}

namespace {
uintptr_t AiOf(void* e) {   // sub_6F5F70 / sub_6F9EC0: *(*(e+0xE8)+0x1C)
    const uintptr_t aic = e ? mem::ReadOr<uintptr_t>((uintptr_t)e + 0xE8, 0) : 0;
    return aic ? mem::ReadOr<uintptr_t>(aic + 0x1C, 0) : 0;
}
}  // namespace

bool Logic(void* e, LogicInfo& o) {
    o = LogicInfo{};
    o.ai = (uint32_t)AiOf(e);
    if (!o.ai) return false;
    const uintptr_t bits = mem::ReadOr<uintptr_t>(o.ai + 0x40, 0);
    o.bit4 = bits ? (uint8_t)((mem::ReadOr<uint32_t>(bits, 0) >> 4) & 1) : 0;
    const uintptr_t slots = mem::ReadOr<uintptr_t>(o.ai + 0x30, 0);
    o.slot4 = slots ? mem::ReadOr<uint32_t>(slots + 0x10, 0) : 0;
    o.vt = o.slot4 ? mem::Vtable((void*)(uintptr_t)o.slot4) : 0;
    if (o.vt == kVtCLReaction) {
        for (uint32_t off = 4; off < 0x88; off += 4) {
            const uint32_t p = mem::ReadOr<uint32_t>(o.slot4 + off, 0);
            if (p > 0x10000u && mem::Vtable((void*)(uintptr_t)p) == kVtCLConflict) { o.childOff = (uint8_t)off; o.childVt = kVtCLConflict; break; }
        }
    }
    return true;
}

}  // namespace v2::engine::fight
