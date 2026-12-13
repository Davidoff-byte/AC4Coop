// engine/shipstate (shipstate.h). Addresses and receipts: shipstate.h, docs/v2/design/ship-sync.md.
#include "shipstate.h"
#include "ship.h"
#include "../core/mem.h"

namespace v2::engine::shipstate {
namespace {

// The engine's own on-stack list (sub_199E100 frame: buf at ebp-0x408, data at ebp-8, cap|flags at ebp-4): the release
// sub_121CCD0 takes &buf and reads data / cap|flags at +0x400 / +0x404.
struct ChildList {
    uint8_t   buf[0x400];
    uintptr_t data;
    uint32_t  capFlags;   // low 14 bits capacity, 0x4000 = no element release, 0x8000 = inline storage; high u16 = count
};
static_assert(sizeof(ChildList) == 0x408, "the engine's list layout (sub_121CCD0 reads +0x400 / +0x404)");

using AppendFn  = void(__thiscall*)(void* ent, void* list);              // sub_5001A0, retn 4
using CompFn    = uintptr_t(__thiscall*)(uintptr_t ent, uintptr_t ci);   // sub_5200C0, retn 4
using ClassFn   = uintptr_t(__cdecl*)();                                 // sub_1711360: mov eax,[0x029DFB6C]; retn
using ReleaseFn = void(__thiscall*)(void* buf);                          // sub_121CCD0
using StageFn   = void(__thiscall*)(uintptr_t destr, int stage);         // sub_19D4910, retn 4

struct Elem { uintptr_t destr; int stage; };

uint8_t Nibble(int stage) { return stage >= 0 && stage < (int)shipwire::kNoStage ? (uint8_t)stage : shipwire::kNoStage; }

// Walks like sub_199E100; fills elems (cap kMaxElems) and the signature. -1: too many elements (nothing usable). With
// apply: when count and signature match, writes its differing stages before the list is released (as sub_199E250 does,
// 0x199E320 inside the walk), *wrote = how many (-1 on a mismatch).
int Walk(void* ent, Elem* elems, uint32_t* sig, const shipwire::Damage* apply, int* wrote) {
    ChildList cl;
    cl.data = (uintptr_t)cl.buf; cl.capFlags = 0x8100;   // 0x199E16F / 0x199E172: inline, capacity 0x100
    ((AppendFn)0x005001A0)(ent, &cl.data);
    const int n = (int)(cl.capFlags >> 16);
    const uintptr_t ci = ((ClassFn)0x01711360)();
    uint32_t h = shipwire::kSigSeed;
    int out = n <= shipwire::kMaxElems ? n : -1;
    for (int i = 0; out >= 0 && i < n; ++i) {
        const uintptr_t hc = mem::ReadOr<uintptr_t>(cl.data + 4u * i, 0);
        const uintptr_t child = hc ? (uintptr_t)mem::HandleObject((const void*)hc) : 0;
        const uintptr_t elem = child ? ((CompFn)0x005200C0)(child, ci) : 0;
        const uintptr_t destr = elem ? mem::ReadOr<uintptr_t>(elem + 0x18, 0) : 0;
        const int stage = destr ? mem::ReadOr<int32_t>(destr + 0x4C, -1) : -1;
        elems[i] = Elem{ destr, stage };
        h = shipwire::SigStep(h, elem ? mem::Vtable((const void*)elem) : 0u, destr != 0);
    }
    if (apply && wrote) {
        *wrote = -1;
        if (out >= 0 && out == apply->n && h == apply->sig) {   // as the restore refuses a count mismatch (0x199E2CC)
            *wrote = 0;
            for (int i = 0; i < out; ++i) {
                const uint8_t want = apply->stage[i];
                if (!elems[i].destr || want == shipwire::kNoStage || Nibble(elems[i].stage) == want) continue;
                ((StageFn)0x019D4910)(elems[i].destr, (int)want);
                ++*wrote;
            }
        }
    }
    ((ReleaseFn)0x0121CCD0)(cl.buf);   // the handles' counts back, a grown list freed (0x199E23B)
    *sig = h;
    return out;
}

}  // namespace

bool Read(void* ent, shipwire::Damage* out) {
    if (!out || !ent || !ship::IsShip(ent)) return false;
    static Elem s_e[shipwire::kMaxElems + 1];   // game tick only
    uint32_t sig = 0;
    const int n = Walk(ent, s_e, &sig, nullptr, nullptr);
    if (n < 0) return false;
    out->sig = sig; out->n = n;
    for (int i = 0; i < n; ++i) out->stage[i] = s_e[i].destr ? Nibble(s_e[i].stage) : shipwire::kNoStage;
    return true;
}

int Write(void* ent, const shipwire::Damage& host) {
    if (!ent || !ship::IsShip(ent)) return -2;
    static Elem s_e[shipwire::kMaxElems + 1];
    uint32_t sig = 0; int wrote = -1;
    if (Walk(ent, s_e, &sig, &host, &wrote) < 0) return -2;
    return wrote;
}

}  // namespace v2::engine::shipstate
