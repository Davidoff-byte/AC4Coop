#pragma once
// The object SDK's engine entry points (engine/objsdk.cpp), one row each, with the signature the gate checks. Pure data,
// shared with tools/objsdk_sigs_check.py (the offline twin). Signatures: IDA make_signature_for_function on AC4BFSP.exe
// 1.08 (2026-12-13, operands wildcarded, shortest unique in the idb). RE: docs/v2/re/object-spawning.md §2.
#include <cstdint>

namespace v2::engine::objsdk {

struct EntrySig {
    const char* name;
    uintptr_t   va;          // where the gate expects it
    const char* pattern;     // IDA style; must match at va
    bool        unique;      // the gate also requires exactly one hit in .text
};

enum EntryId { kInstantiate, kSetPosition, kWorldAdd, kWorldRemove, kQueueAdd, kGetComponent, kEntryCount };

constexpr EntrySig kEntries[kEntryCount] = {
    // Entity instantiate (Begin(0,1) / src->vt[3] Duplicate / End; sets +0x50 |= 4|8|0x800000): thiscall(src, Entity** out).
    // Used by SmokeBomb_Spawn 0x01462DB0, the SpawnObjectParams build 0x01128740 and 40 more engine sites (§3).
    { "Instantiate", 0x00527BA0u, "55 8B EC 56 6A 01 6A 00 8B F1 E8 ? ? ? ? 8B 06", true },
    // Entity::SetPosition: thiscall(ent, __m128* pos 16-aligned); keeps +0x4C, writes +0x40, then sub_637B40(ent+0x10).
    { "SetPosition", 0x00431490u, "55 8B EC 56 8B F1 8B 4E ? 85 C9 74 ? E8 ? ? ? ? 0F 28 05", true },
    // World::AddEntity: thiscall(world, ent) -> sub_5A8A80(world, ent, 0xFFFF, 0), the queued add (entity-lifecycle F1).
    { "WorldAdd", 0x0070E860u, "55 8B EC 8B 45 ? 6A 00 68 FF FF 00 00", true },
    // World::RemoveEntity: thiscall(world, ent) -> sub_5A8AC0(world, ent), the queued remove. Too short to be unique.
    { "WorldRemove", 0x0070E880u, "55 8B EC 8B 45 ? 50 51 E8 ? ? ? ? 83 C4 08 5D C2 04 00", false },
    // Queued add: cdecl(world, ent, u16 cbId (0xFFFF = ent+0xA8), int flag). Every world add of an entity goes through it.
    { "QueueAdd", 0x005A8A80u, "55 8B EC 8B 45 ? B9 FF FF 00 00 66 3B C1", true },
    // Entity::GetComponentByType: thiscall(ent, desc) (binary search on desc+0x2C/+0x2E).
    { "GetComponent", 0x005200C0u, "55 8B EC 56 8B F1 8B 4D ? 8D 45 ? 50 51 8B CE E8 ? ? ? ? 0F B7 56", true },
};

// The probe's function hooks steal these whole, position-independent instructions.
constexpr uint8_t kInstantiatePro[6] = { 0x55, 0x8B, 0xEC, 0x56, 0x6A, 0x01 };   // push ebp; mov ebp,esp; push esi; push 1
constexpr uint8_t kQueueAddPro[6]    = { 0x55, 0x8B, 0xEC, 0x8B, 0x45, 0x10 };   // push ebp; mov ebp,esp; mov eax,[ebp+10h]

}  // namespace v2::engine::objsdk
