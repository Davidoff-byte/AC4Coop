#pragma once
// Engine layer: world and local player (ARCHITECTURE.md R7). Receipts: decomp/units.json 0054D4D0 (GetCurrentWorld),
// 0070E810 (World::GetPlayer), 013905A0 (AIEntityHelper::GetHuman). These three are read-only getters; they are the one
// documented exception to R1 (the tick has to find the player's Human before it can run).
#include <cstdint>

namespace v2::engine {

void* CurrentWorld();                 // null while loading
void* LocalPlayerEntity();            // null when no world or no player
void* LocalPlayerHuman();             // the Human component of the local player, or null
// The engine's ground probe sub_47EC30 (receipt 0047EC30: cdecl(World*, vec4* pos, float* outZ, 0, halfLen) -> bool; rays
// from pos + halfLen down to pos - halfLen, collision layer 11; the DevTools pilot's ground command, which S-stealth's
// street spots used live). Game tick. False: no world or no loaded ground in that span.
bool  GroundZ(float x, float y, float z, float halfLen, float* outZ);
// The current World's pause counter (pure reads, any thread): world manager *0x02AC1630, current world at +0x50
// (sub_54D4D0), counter at World +0x8BC (sub_5698C0 / sub_70E840: the world graph's "is paused" branches take it as
// paused when > 0; sub_415210 walks the manager's world list +0x3C/+0x42 the same way). -1: no world or unreadable.
// UNVERIFIED that the world map / menus raise it (no writer found statically; [Log] PauseProbe measures it).
int   WorldPauseCount();
// The engine loop's pass counter dword_4DD9688 (pure read, any thread): EngineLoop sub_45C280 increments it on every pass
// unless loop+0x3A (the loop instance is *0x02ABEC00, run from WinMain via sub_47B900). It keeps counting while the world
// is paused and our tick (the player's Human update) does not run; a hung game stops it. UNVERIFIED until PauseProbe run 3.
uint32_t EngineFrames();

}  // namespace v2::engine
