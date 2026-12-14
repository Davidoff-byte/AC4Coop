#pragma once
// sync/regroup ([Coop] RegroupKey, a virtual-key code, default 0 = off): press it on foot and you go to the partner's
// side. Edge-triggered, only while this game has focus (GetAsyncKeyState is system-wide), at most once per 2 s.
// - Both players on the ground (context 4: avatar LocalContext / PeerStand), the partner's body in our world and not on
//   its ghost's deck.
// - The spot: 1.2 m behind the partner's body here, else beside it (left, right), else its own spot; the first whose
//   loaded ground (sdk::world::GroundZ, from 0.9 m above the partner's feet down 1.5 m either way) is within 1 m of the
//   partner's feet. None: refused (the partner's area is not loaded here, or a wall).
// - The move: Entity::SetGlobalMatrixInternal on our player (sdk::drive::Drive, physics on), facing the partner's way.
// - At sea, holding our Jackdaw's wheel (CaptainAtWheel 1): our ship goes 80 m off the side of the partner's ghost (its
//   matrix row 0), with the ghost's rotation and our height (engine/ship Drive); refused within 150 m or with no ghost.
// - N players: each press goes to the next live partner after the one the last press went to (docs/v2/design/n-players.md).
// - With [Coop] TravelFollow >= 1 and the partner in another world (sync/travel PartnerElsewhere): a fast travel to its
//   last destination (or the one entry into its world) through the engine's FastTravelEntry::Travel (sync/travel).
// Every press logs its result or its refusal reason; "[Stats] regroup" every 5 s. Game tick only.
namespace v2::regroup {
void Init();
// Any thread (the DevTools pilot's regroup command, S-regroup): one press handled at the next tick as if the key went
// down (the key and focus check aside: a background rig cannot give the game the foreground). False: the module is off.
bool TestPress();
// Game tick (sync/travel): one press at the next tick, after a cross-world regroup travel arrived in the partner's world
// (S-travel run 1: the travel lands at the partner's fast-travel point, which its ship had sailed 300 m from).
bool PressAfterTravel();
}
