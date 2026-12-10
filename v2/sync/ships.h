#pragma once
// sync/ships (phase 4a, docs/v2/design/phase4-sea.md): the host's AI ships on the guest ([Coop] AiShips=1).
//  - Host: every ship on the naval list within ShipSyncRadiusM of a player (not its own Jackdaw, not class 7) gets a NetId
//    (MakeNetId(0, 0x800000 | n): bit 23 keeps ship ids apart from guard ids) and a kShip record at 20 Hz; a ship
//    unseen 10 s ends with kShipGone.
//  - Guest: each NetId binds one local hull of the same class (v1 ShipClassBind mode 2: sticky, else the nearest free hull
//    of that class within 3 km in the plane; never the Jackdaw, never a steal), driven every tick from the shared
//    interp buffer at host now - AiShipDelayMs with the hull's own physics drive off (engine/ship). With
//    GuestShipTraffic=0 the guest declines its own naval spawn requests while in world (engine/spawnkey, v1
//    GuestNoShipTraffic, T1 PASS), so every AI ship there is a host ship.
// Measures (5 s "[Stats] ships"): bound / unbound / guest-only hulls within 1 km, frames over 15 m/s^2, steps over 1 m;
// "[Ship] track" lines (2 Hz, the 8 ships nearest our player) for tools/ship_judge.py.
#include <cstdint>

namespace v2::ships {

void Init();
// [Coop] SharedRewards (sync/rewards): the ship whose boarding ran on our copy ([Coop] Boarding: the host's localBoard /
// the guest's boarding), while it runs and for 30 s after its end; 0 none. Game tick only.
uint32_t LocalBoardingNetId(uint64_t nowUs);
// Guest: the host's max hull of a bound ship (from its AI ship stream; 0 unknown). Our bound hull keeps its own max
// (S-rewards run 1: 10.0 where the host's is 350.0; the mirror sets the hull only). Game tick only.
float HostMaxHull(uint32_t netId);
// [Coop] CrewDeck (sync/deck): the host NetId of a hull on this copy (host: a ship it streams; guest: the hull bound to
// a host ship), and back. 0 / null: none. Tick thread.
uint32_t NetIdOfHull(void* ent);
void*    HullOfNetId(uint32_t netId);
uint32_t NetIdOfLogic(void* gcl);     // [Coop] SinkDrops: by GcLShip (game tick)
void*    LogicOfNetId(uint32_t netId); // the GcLShip of the hull for netId here (game tick), null when none

}  // namespace v2::ships
