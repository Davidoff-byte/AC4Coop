#include "world.h"
#include "Hook.h"

#include "scimitar/World.h"
#include "scimitar/Entity.h"
#include "scimitar/AI/AIEntityHelper.h"

namespace v2::engine {

void* CurrentWorld() { return World::GetCurrentWorld(); }

void* LocalPlayerEntity() {
    World* w = World::GetCurrentWorld();
    return w ? (void*)w->GetPlayer() : nullptr;
}

void* LocalPlayerHuman() {
    Entity* p = (Entity*)LocalPlayerEntity();
    return p ? (void*)AIEntityHelper::GetHuman(p) : nullptr;
}

bool IsLocalPlayerHuman(void* human) { return human && LocalPlayerHuman() == human; }
bool GroundZ(float x, float y, float z, float halfLen, float* outZ) {
    World* w = World::GetCurrentWorld();
    if (!w || !outZ) return false;
    struct alignas(16) V4 { float x, y, z, w; } p = { x, y, z, 0.0f };
    float r = 0.0f;
    if (!Hook::CallCdeclMethod<bool>(0x0047EC30, (void*)w, &p, &r, (void*)nullptr, halfLen)) return false;
    *outZ = r;
    return true;
}

}  // namespace v2::engine
