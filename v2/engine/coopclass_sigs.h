#pragma once
// The co-op classes' engine entry points (engine/coopclass.cpp), one row each, with the signature the gate checks.
// Pure data, read by tools/coopclass_sigs_check.py (offline oracle against the reference exe) and compiled by the gate.
// Signatures: IDA make_signature_for_function on AC4BFSP.exe 1.08 (2026-12-14, operands wildcarded, shortest unique).
// RE: docs/v2/re/coop-classes.md.
#include <cstdint>

namespace v2::engine::coopclass {

struct EntrySig {
    const char* name;
    uintptr_t   va;          // where the gate expects it
    const char* pattern;     // IDA style; must match at va
    bool        unique;      // the gate also requires exactly one hit in .text
};

enum EntryId { kHumanUpdate, kAnimalUpdate, kEntryCount };

constexpr EntrySig kEntries[kEntryCount] = {
    // Human vt slot 14 (the per-frame update), thiscall ecx = Human, no stack args, plain retn (0x016FAAF2). Only
    // reference: the vtable slot 0x026EBBE8 (no direct call). The co-op tick's detour 0x016FAACD is inside, past the
    // signature.
    { "HumanUpdate", 0x016FA7D0u,
      "53 8B DC 83 EC 08 83 E4 F0 83 C4 04 55 8B 6B ? 89 6C 24 ? 8B EC 83 EC 28 56 57 6A 00 6A 00 8B F1", true },
    // AnimalActor vt slot 14, thiscall ecx = AnimalActor, no stack args; tail jmp 0x01C5ED00 (plain retn).
    { "AnimalUpdate", 0x01C9B7D0u, "56 8B F1 E8 ? ? ? ? 6A 00 8B CE E8 ? ? ? ? 8B CE", true },
};

struct SlotSig {
    const char* name;
    uintptr_t   vtable;
    unsigned    slot;
    EntryId     entry;       // the slot must hold this entry's resolved address
};

// Primary vtables. Only references in the exe (byte search for each address, 2026-12-14): the class's ctor and dtor
// stores, so no engine code tells a class apart by comparing a vtable pointer.
constexpr uintptr_t kHumanVt  = 0x026EBBB0u;   // Human +0 (ctor store 0x017048D8, dtor sub_1701C20); 25 slots
constexpr uintptr_t kAnimalVt = 0x0272CAF0u;   // AnimalActor +0 (stores 0x01C79061, 0x01C833AF); 20 slots
constexpr unsigned  kHumanSlots  = 25;         // slot 25 = 0x412B3333 (a float constant), not code
constexpr unsigned  kAnimalSlots = 20;         // slot 20 = "PlayerShip" (a string), not code
constexpr unsigned  kUpdateSlot  = 14;

constexpr SlotSig kSlots[] = {
    { "Human[14]", kHumanVt, 14, kHumanUpdate },
    { "AnimalActor[14]", kAnimalVt, 14, kAnimalUpdate },
};

}  // namespace v2::engine::coopclass
