#pragma once
// Engine layer: the game's own naval rewards ([Coop] SharedRewards; docs/v2/design/shared-rewards.md). IDA, AC4BFSP.exe:
//  - SINK. An AI ship's Sinking state enter (sub_1235600, state vtable 0x026A1908 slot 8 via sub_1236150) posts *0x04DEAE3C
//    and *0x04DEAE54 on the ship (0x1235BFA / 0x1235C2C, unless state 0x028EA5D0 is active). They enter the two drop
//    states 0x028EA9E8 (idx 86) and 0x028EAD08 (idx 89), whose enters are sub_1205B30 (supply) and sub_1205E20 (survivors)
//    (thiscall, this = the state, GcLShip at +0xC, no stack args; called by the thunks sub_120FD30 / sub_120FD50, which
//    `retn 4`). Each tests the ship's last attacker (the cell at GcLShip+0x5D0) against the local player's ship (the cell
//    at *(GcLShip+0x570)+0x1674, read by sub_105B470): only "no attacker" or "our ship" pass (0x1205B61 / 0x1205E94).
//    Then a roll of the global LCG (*0x04DD992C +4: seed = 1664525 * seed + 1013904223, roll = (seed >> 8) * 2^-24)
//    against NavalDropSupplyProbability (+0xFC) / SurvivorProbability (+0x120) drops the floating supply / survivors
//    (sub_1205A70 / sub_1205D60: SSrvNavalSupplyDrop offset, type +0xF8 / +0x118, TryDropNavalSupply sub_19AF560). The
//    reward is that drop: the player collects it by sailing through it (the survivors' action ActionSavePirates,
//    sub_1B49500: crew (inventory type 56) below its max, else reales (type 1)). No immediate inventory grant on the sink
//    path was found (design doc: METHOD / COVERED / NAMES).
//  - With Naval, the host's AI ship hit last by the partner has the partner's ghost as its attacker, so the host's copy
//    drops nothing. DropGates: detours on both enters; when the policy says so (the attacker is a partner's ghost and we
//    hit the ship recently), the attacker cell is our own ship's cell for the original call only, so the engine's own
//    gate, roll and drop run unchanged. The swap is a refcounted handle assign (the engine's idiom: +1, exchange, and
//    on restore a compare-exchange; if the engine replaced the cell meanwhile, the old cell we hold is released).
//  - CAPTURE. The boarding battle's outcome handler sub_12FEB00 (0x12FEC81..0x12FECA0) gives the captured ship's plunder:
//    sub_17F50E0(*(battle+0xDC)+0xE4, &playerCell, 1) (cdecl; its only caller), which gives each item through
//    sub_17F1310(type, &cell, count, 0, 0, 1) (cdecl; the player via sub_12E7CE0(*0x04DEEDDC, &cell), then the inventory
//    adder sub_19DB360(&h, count, type, 0, 0, 1), message *0x04E27060). PlunderTap records the items sub_17F1310 gives
//    while sub_17F50E0 runs on that thread. Grant gives an item to our own player the same way (sub_12C20A0 for the cell,
//    as sub_12FEB00 does at 0x12FEC81). Count reads one inventory count (sub_19DB9B0(&h, type, &out), thiscall retn 8,
//    h = *(*(ent+0xE8)+0x1C) as sub_6F5F70 reads it).
#include <cstdint>

namespace v2::engine::rewards {

// ---- sink: the drop gates (any thread; the policy must be thread-safe) ----------------------------------------------
enum : uint8_t { kSupply = 0, kSurvivors = 1 };
enum : uint8_t { kAttNone = 0, kAttLocal = 1, kAttGhost = 2, kAttOther = 3 };
// Decides whether a partner-ghost attacker counts as us for this ship: gcl / ent of the ship, peer = the ghost's owner.
using GatePolicy = bool (*)(void* gcl, void* ent, int peer, uint32_t* ageMsOut);
bool InstallDropGates(GatePolicy policy);
struct GateRec {
    uint8_t  kind, att, swapped, rolled;   // rolled: the LCG advanced during the original call (UNVERIFIED alone: global RNG)
    int8_t   peer;                         // the ghost's owner when att == kAttGhost, else -1
    void*    gcl; void* ent;
    float    prob, roll;                   // the state's probability field and the roll the advance gives
    uint32_t ageMs;                        // the policy's local-hit age (0xFFFFFFFF: none)
};
bool TakeGate(GateRec* out);               // game tick: one record per drop-state enter
// The partner ghosts' entities, set by the sync layer (index = peer id; null clears).
void SetGhostEntity(int peer, void* ent);

// ---- capture: the plunder tap --------------------------------------------------------------------------------------
constexpr int kMaxItems = 16;
struct Plunder { uint8_t n; uint32_t type[kMaxItems], count[kMaxItems]; uint32_t dropped; };
bool InstallPlunderTap();
bool TakePlunder(Plunder* out);            // game tick: one record per sub_17F50E0 call that gave something

// ---- game tick only --------------------------------------------------------------------------------------------------
bool Grant(uint32_t type, uint32_t count); // sub_17F1310(type, &ourCell, count, 0, 0, 1)
bool Count(uint32_t type, uint32_t* out);  // our inventory count of type (sub_19DB9B0)
// Why the last Count / Max failed: 0 ok, 1 no player cell (sub_12C20A0), 2 no owner entity (sub_12E7CE0), 3 no inventory
// handle (*(*(ent+0xE8)+0x1C)), 4 the inventory call returned 3.
int LastQueryStep();
// The add by item (settings handle slot, e.g. engine/itemtable ListSlot): sub_17F11E0(slot, &cell, count, 1, 0, 1), as
// sub_1B0AB50. Has: sub_17F1030(slot, &cell) (1 have, 0 not, -1 no player cell). Person-attended use only.
int HasItem(const uint32_t* slot);
// The player's current tool (enum of sub_1310BF0: 4 RopeDart, 16-18 Blowpipe darts) and weapon (sub_1310AA0 enum), as the
// debug HUD sub_15F6D00 reads them: sub_13AB100 / sub_13AAE40 on the player's component handle. st* = the call's status
// (3 = no implementor). False when there is no player owner.
bool Selector(int* tool, int* weapon, int* stTool, int* stWeapon);
bool GrantItem(const uint32_t* slot, uint32_t count);
bool Max(uint32_t type, uint32_t* out);    // our inventory max of type (sub_19DB9F0; crew 56 is capped by it)

}  // namespace v2::engine::rewards
