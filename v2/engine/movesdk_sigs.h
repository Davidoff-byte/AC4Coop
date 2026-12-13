#pragma once
// The movement SDK's engine entry points (engine/movesdk.cpp), one row each, with the signature the gate checks.
// Pure data, shared with tests/test_sigscan.cpp so a typo fails offline. Signatures from IDA
// make_signature_for_function on AC4BFSP.exe 1.08 (2026-12-13, operands wildcarded, shortest unique in the idb);
// SetDirection is too short to be unique and is gated by its exact bytes plus its vtable slot instead.
// RE: docs/v2/re/movement-stack.md §1c (nav drive, measured) and §1a/§1a2 (ground intent, static + Pilot run).
#include <cstdint>

namespace v2::engine::movesdk {

struct EntrySig {
    const char* name;
    uintptr_t   va;          // where the gate expects it
    const char* pattern;     // IDA style; must match at va
    bool        unique;      // the gate also requires exactly one hit in .text
};

enum EntryId { kNavigateToPosition, kNavStart, kNavLocate, kSetSpeedRatio, kSetDirection, kEntryCount };

constexpr EntrySig kEntries[kEntryCount] = {
    // CSrvNavigation slot 49, thiscall, 12 dword args, retn 30h (0x01793783).
    { "NavigateToPosition", 0x01793650u,
      "53 8B DC 83 EC 08 83 E4 F0 83 C4 04 55 8B 6B ? 89 6C 24 ? 8B EC 81 EC 08 01 00 00 56 89 4D ? 57 8D 8D ? ? ? ? E8",
      true },
    // Nav statechart start (svc slot 8 sub_1792F10 + root state), thiscall ecx = svc, plain retn.
    { "NavStart", 0x00A011D0u, "56 57 8B F1 E8 ? ? ? ? 8B 46 ? 0F B7 78", true },
    // CSrvNavigation slot 45 UpdateNavLocation, thiscall ecx = svc, plain retn.
    { "NavLocate", 0x0179CDF0u,
      "53 8B DC 83 EC 08 83 E4 F0 83 C4 04 55 8B 6B ? 89 6C 24 ? 8B EC 83 EC 68 56 8B F1 8B 86 ? ? ? ? 57 85 C0", true },
    // IHumanGround slot 1, thiscall (ecx = IHumanGround*, float), retn 4; builds the FSM lazily, writes data+0x98.
    { "SetSpeedRatio", 0x01D51690u,
      "55 8B EC 56 8B F1 83 BE ? ? ? ? ? 75 ? A1 ? ? ? ? 50 6A 10 68 80 0A 00 00 E8 ? ? ? ? 50 6A 10 68 80 0A 00 00 E8 "
      "? ? ? ? 83 C4 18 85 C0 74 ? 8B C8 E8 ? ? ? ? EB ? 33 C0 89 86 ? ? ? ? 8B B6 ? ? ? ? 83 7E ? ? 75 ? 6A 00 8B CE "
      "E8 ? ? ? ? 8B 76 ? 8B 4E ? F3 0F 10 45", true },
    // IHumanGround slot 0: push ebp; mov ebp,esp; mov ecx,[ecx-4]; pop ebp; jmp sub_56BDD0 (movaps [ecx+20h]), retn 4.
    { "SetDirection", 0x01CB91B0u, "55 8B EC 8B 49 FC 5D E9", false },
};

struct SlotSig {
    const char* name;
    uintptr_t   vtable;
    unsigned    slot;
    EntryId     entry;       // the slot must hold this entry's resolved address
};

constexpr uintptr_t kNavSvcVt      = 0x026F4B70u;   // CSrvNavigation
constexpr uintptr_t kHumanGroundVt = 0x026E8AE8u;   // HumanGround +0 (ctor 0x016D8690)
constexpr uintptr_t kIHumanGroundVt = 0x026E7DC0u;  // HumanGround +0x10 (only xref: ctor store 0x016D8767)

constexpr SlotSig kSlots[] = {
    { "CSrvNavigation[49]", kNavSvcVt, 49, kNavigateToPosition },
    { "CSrvNavigation[45]", kNavSvcVt, 45, kNavLocate },
    { "IHumanGround[1]", kIHumanGroundVt, 1, kSetSpeedRatio },
    { "IHumanGround[0]", kIHumanGroundVt, 0, kSetDirection },
};

}  // namespace v2::engine::movesdk
