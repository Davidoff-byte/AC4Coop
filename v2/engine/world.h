#pragma once
// Engine layer: world and local player (ARCHITECTURE.md R7). Receipts: decomp/units.json 0054D4D0 (GetCurrentWorld),
// 0070E810 (World::GetPlayer), 013905A0 (AIEntityHelper::GetHuman). These three are read-only getters; they are the one
// documented exception to R1 (the tick has to find the player's Human before it can run).
namespace v2::engine {

void* CurrentWorld();                 // null while loading
void* LocalPlayerEntity();            // null when no world or no player
void* LocalPlayerHuman();             // the Human component of the local player, or null
bool  IsLocalPlayerHuman(void* human);
// The engine's ground probe sub_47EC30 (receipt 0047EC30: cdecl(World*, vec4* pos, float* outZ, 0, halfLen) -> bool; rays
// from pos + halfLen down to pos - halfLen, collision layer 11; the DevTools pilot's ground command, which S-stealth's
// street spots used live). Game tick. False: no world or no loaded ground in that span.
bool  GroundZ(float x, float y, float z, float halfLen, float* outZ);

}  // namespace v2::engine
