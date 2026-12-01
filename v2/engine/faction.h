#pragma once
// Engine layer: an entity's faction and the hostility between two (static map 2026-12-01; docs/design/
// records-keyed-by-faction-2026-11-16.md for the land side):
// - ResolveFaction sub_133A4C0(ent): ai = *(*(ent+0xE8)+0x1C) (sub_6F5F70); when the type gate sub_F916A0(ai) holds,
//   the faction is ai+0xA4; else sub_11DDD60(ent): the handle cell at +0x150 of the entity's logic of sub_11C1550's class
//   (sub_11D9220), else at +0x138 of sub_11C15B0's class (sub_11D9380), else a default.
// - EnemyOf sub_17114C0(a, b): b's faction is in the list at a's faction +0x14 (sub_19017C0).
// Why: S-sea-defaults runs 4 and 6: the host's AI ships fired at the partner's ghost unprovoked (and hit the host's own
// ship beside it); the ghost is built from an AI ship's spawn spec, so it may carry that ship's faction, not the player's.
// UNVERIFIED live: which path a ship's faction takes, and that copying the player's faction makes the AI treat the ghost
// as it treats the player.
#include <cstdint>

namespace v2::engine::faction {

struct Info {
    uint32_t faction = 0, factionVt = 0;   // ResolveFaction and the object's first dword
    uint32_t ai = 0, aiFac = 0;            // *(*(ent+0xE8)+0x1C) and its +0xA4
    uint32_t logic1 = 0, cell1 = 0;        // sub_11D9220 and its +0x150 handle cell
    uint32_t logic2 = 0, cell2 = 0;        // sub_11D9380 and its +0x138 handle cell
    char     path = '?';                   // which source ResolveFaction's answer equals: 'a' ai, '1', '2', '0' none
};

bool Read(void* ent, Info* out);          // game tick (the logic walks build temp arrays)
int  EnemyOf(void* a, void* b);           // game tick: 1 / 0, -1 if either is null
// Game tick: give dst the faction src resolves to, on the path dst's own faction takes ('a': ai+0xA4 raw; '1' / '2': the
// handle cell, refcounted as the engine stores handles). Returns the path written, or 0.
char Copy(void* dst, void* src);
// DevTools experiment: the GcLShip's player-ship byte (+0x398; IsPlayerShip vfunc 184 = sub_121F100) set to 1, checked
// vtable 0x026A34E8 and +0xA4 == ent. Game tick.
bool SetPlayerShipFlag(void* gcl, void* ent);

// [Coop] GhostNeutral: a detour on EnemyOf (sub_17114C0, cdecl(a, b)) answers 0 when a or b is a registered ghost entity
// and the switch is on (S-faction run 1: the AI rated the ghost hostile through EnemyOf; S-ghostflag run 1: the player-ship
// byte did not spare it). Raw compares only in the detour (any thread).
bool InstallNeutral();
void SetGhostEnt(int slot, void* ent);   // slot 0-3, null clears
void SetNeutral(bool on);
uint32_t Neutralized();                  // EnemyOf answers turned to 0 so far
// The same switch also drops the AI's fire-at-target orders aimed at a ghost (sub_18FC930, the GcLShip order handler's case 0
// with a target: S-ghostneutral run 2, EnemyOf alone halved the hits). FireBlocked: orders dropped so far.
uint32_t FireBlocked();

}  // namespace v2::engine::faction
