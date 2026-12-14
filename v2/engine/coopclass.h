#pragma once
// Engine layer: co-op classes (docs/v2/re/coop-classes.md). Kamzik's advice, "add custom coop specific classes into the
// game instead of hooking existing code", for the bodies co-op drives: the partner's puppet, the host's guards on the
// guest, owned and replica NPCs and animals.
//
// A co-op class derives from an engine class the way the engine's own classes do: its vtable is a copy of the base's
// (Human 0x026EBBB0, AnimalActor 0x0272CAF0) with the per-frame update (slot 14) overridden. Adopt(body) points that one
// body's primary vtable at the copy. From then on the engine itself calls the class's update for that body, on the
// body's own update thread, once per frame: the class runs the engine's update, then the co-op work for that body. No
// code byte is patched and no shared vtable slot is changed; every other body keeps the base class. To the engine the
// body is still a Human / AnimalActor: every other slot, the class descriptor (slot 5 getter) and the secondary vtables
// (+0x10C / +0x110 / +0x114 on Human) are the base's. The engine's own destructor puts the base vtable back.
//
// Static receipts (AC4BFSP.exe 1.08, IDA 2026-12-14): slot 14 is the only reference to each update function; both are
// thiscall with no stack argument and a plain retn; no engine code compares an object's vtable pointer to either base
// (byte search for both addresses: ctor and dtor stores only). The gate checks both functions and slots at start-up and
// turns the classes off on any mismatch. AC4BFMP.exe is not covered.
#include <cstdint>
#include <intrin.h>

namespace v2::engine::coopclass {

enum Kind : int { kHuman = 0, kAnimal = 1, kKinds = 2 };

// The co-op work of one body, after the engine's update of it (its own update thread). Set once by the tick (init).
using UpdateFn = void (*)(void* actor, int kind);

bool Gate();                 // main init, before modules::Init: checks, then builds the class vtables
bool Ready();
void Enable(bool on);        // init: [Coop] CoopClasses; Adopt refuses while off
bool Enabled();              // Ready() && Enable(true)
void SetUpdate(UpdateFn fn); // init only

// Make `actor` a body of its co-op class (CoopHuman / CoopAnimal). A single atomic swap of its primary vtable pointer,
// only from the base class's vtable (another mod's or the engine's other classes are left alone). True when the actor
// is now (or already was) a co-op body. Any thread; the caller holds the body alive (handle checked).
bool Adopt(void* actor);
// Back to the base class (the engine's update only). True when it was a co-op body. Not for a freed body.
bool Release(void* actor);
// kHuman / kAnimal for a co-op body, -1 otherwise. One 4-byte read; the caller knows the pointer is readable.
int  KindOf(const void* actor);
const char* ClassName(int kind);   // "CoopHuman", "CoopAnimal"

struct Stats {
    uint32_t adopts, already, refused, releases;
    uint32_t updates[kKinds];
};
Stats Counters();

// Pure (unit-tested): the class vtable of a base. out[0] = base[-1] (the dword before the table, kept for readers of
// vt[-1]); out[1..slots] = base[0..slots-1] with out[1 + updateSlot] = update. Returns the class vtable (out + 1).
inline uint32_t* BuildVtable(const uint32_t* base, unsigned slots, unsigned updateSlot, uint32_t update, uint32_t* out) {
    out[0] = base[-1];
    for (unsigned i = 0; i < slots; ++i) out[1 + i] = base[i];
    if (updateSlot < slots) out[1 + updateSlot] = update;
    return out + 1;
}
// Pure (unit-tested): swap *(uint32_t*)obj from `from` to `to` atomically; true when it held `from`.
inline bool SwapVptr(void* obj, uint32_t from, uint32_t to) {
    return (uint32_t)_InterlockedCompareExchange((volatile long*)obj, (long)to, (long)from) == from;
}

}  // namespace v2::engine::coopclass
