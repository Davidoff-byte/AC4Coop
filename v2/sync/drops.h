#pragma once
// sync/drops ([Coop] SinkDrops, default 0; docs/v2/re/world-objects.md R1; the owner: "no duplicate ANYTHING"): a sinking
// ship's floating drops (supply barrels, survivors) are rolled on each copy from its own timer-seeded random stream, so
// one copy dropped and the other did not (or both, and both players could take them). Here the first copy whose roll
// passes sends kSinkDrop {ship NetId, kind}; the other copy forces the same drop through the engine's own drop function;
// each copy drops each kind at most once per ship. Symmetric. Ships are matched by sync/ships NetIds (host AI ships).
namespace v2::drops {
void Init();
}
