#pragma once
// Engine layer: a read-only count of the fight hits the engine posts to chosen bodies (docs/v2/design/phase3-combat.md
// 3c oracle, the first half of 3d). Port of v1 PlayerDamageProbe H1 (src/player_damage_probe.cpp:7-10, 118-205).
// 0x0064A080 (IDA 2026-11-29): `push ebp; mov ebp,esp; mov ecx,[ebp+8]; test ecx,ecx; jz; call sub_5220E0; pop ebp;
// retn 4` = event vt[9] "listener for receiver", reached from EventPost 0x0064A020 as thiscall(ev, recv) (0x64A024
// `mov esi,ecx` .. 0x64A031 `call [vt+24h]`). Shared by FightDamageEvent (vt 0x02700720) and DamageEvent (0x027214B8).
// FightDamageEvent: +0x54 phase (1 = hit, 0x186B390), +0x58 attacker handle (entity = [h+8] < 0 ? [h] : 0).
#include <cstdint>

namespace v2::engine::fight {

constexpr int kSlots = 2;   // S-combat: 0 = the guest's body (puppet), 1 = the local player (context control)

struct HitCounts {
    uint32_t fde;        // FightDamageEvents posted to the slot's body (any phase)
    uint32_t hits;       // of those, phase 1 (a hit)
    uint32_t attackers;  // distinct attacker entities among the hits (up to 16 remembered)
    uint64_t firstFdeUs; // clock::NowUs of the first FDE since the last ArmFirst(), 0 = none yet
};

bool InstallHitWatch();                  // init thread
void Watch(int slot, void* body);        // game tick: the body to count in this slot (nullptr = none)
HitCounts Counts(int slot);              // any thread
void ArmFirst(int slot);                 // game tick: forget firstFdeUs, so the next FDE stamps it

}  // namespace v2::engine::fight
