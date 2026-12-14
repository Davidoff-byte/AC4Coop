#pragma once
// sdk::world - the current world and the local player (engine/world.h; receipts and thread notes there).
#include "../engine/world.h"

namespace v2::sdk::world {

using engine::CurrentWorld;          // null while loading
using engine::LocalPlayerEntity;     // null when no world or no player
using engine::LocalPlayerHuman;      // the local player's Human, or null
using engine::GroundZ;               // game tick: the engine's ground probe sub_47EC30
using engine::WorldPauseCount;       // any thread, pure reads
using engine::EngineFrames;          // any thread, pure read

}  // namespace v2::sdk::world
