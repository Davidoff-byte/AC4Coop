#include "world.h"
#include "Hook.h"
#include "../core/mem.h"

#include "scimitar/World.h"
#include "scimitar/Entity.h"
#include "scimitar/AI/AIEntityHelper.h"

namespace v2::engine {

void* CurrentWorld() { return World::GetCurrentWorld(); }

uint32_t EngineFrames() { return mem::ReadOr<uint32_t>(0x04DD9688u, 0u); }

int WorldPauseCount() {
    const uint32_t mgr = mem::ReadOr<uint32_t>(0x02AC1630u, 0u);
    const uint32_t w = mgr ? mem::ReadOr<uint32_t>(mgr + 0x50, 0u) : 0u;
    int32_t c = -1;
    if (!w || !mem::Read(w + 0x8BC, &c)) return -1;
    return c;
}

void* LocalPlayerEntity() {
    World* w = World::GetCurrentWorld();
    return w ? (void*)w->GetPlayer() : nullptr;
}

void* LocalPlayerHuman() {
    Entity* p = (Entity*)LocalPlayerEntity();
    return p ? (void*)AIEntityHelper::GetHuman(p) : nullptr;
}

static void* HandleTarget(uint32_t h) {
    // A handle object: target = *(h) & (*(h+8) >> 31) (the engine's own resolve, e.g. sub_5DAC50).
    uint32_t p = 0; int32_t f = 0;
    if (!h || !mem::Read(h, &p) || !mem::Read(h + 8, &f)) return nullptr;
    return (void*)(uintptr_t)(p & (uint32_t)(f >> 31));
}

bool FocusProbe(FocusSnap& out) {
    const uint32_t ent = (uint32_t)(uintptr_t)LocalPlayerEntity();
    const uint32_t world = ent ? mem::ReadOr<uint32_t>(ent + 0x5C, 0u) : 0u;
    const uint32_t obj = world ? mem::ReadOr<uint32_t>(world + 0x808, 0u) : 0u;
    if (!obj) return false;
    out.obj = (void*)(uintptr_t)obj;
    out.base = HandleTarget(mem::ReadOr<uint32_t>(obj + 0x5C, 0u));
    out.override_ = HandleTarget(mem::ReadOr<uint32_t>(obj + 0x60, 0u));
    float p[4] = {};
    if (mem::Read((const void*)(uintptr_t)(obj + 0x90), p, sizeof(p))) { out.pos[0] = p[0]; out.pos[1] = p[1]; out.pos[2] = p[2]; }
    return true;
}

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
