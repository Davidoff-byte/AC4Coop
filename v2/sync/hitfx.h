#pragma once
// sync/hitfx (phase 3E, [Coop] HitFx, [Log] HitFx): melee hit FX and hit sounds on the watcher's copy.
// A melee hit's blood FX and impact sound are played by the attacker's own fight scope (engine/hitfx), which runs only on
// the copy where the fight runs natively; a puppet or a replica guard elsewhere plays the attack's animation without them.
// HitFx: every native SpawnBlood here whose attacker is our player or a guard we own, and whose target is a synced body
// (a guard with a NetId, our player, a partner's puppet), goes to every peer as kHitFx; a peer plays SpawnBlood's normal-hit
// FX on its body of the target and the weapon's hit sound there (sdk::combat::hitfx::Replay).
// [Log] HitFx: the FX check's counts ("[FX] ..." lines): native captures, StartFX hit-getter calls on our player, the
// puppets and the guards in recent hits, relays sent / received / replayed.
namespace v2::hitfx {
void Init();   // no-op unless [Coop] HitFx or [Log] HitFx
}
