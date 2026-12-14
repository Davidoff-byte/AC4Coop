#pragma once
// sdk::entity - who a body is and whether it is still there (engine/npc.h: handle reads, crash notes 0x00520FFC /
// 0x0052111C; all pure reads, any thread unless noted).
//
// Lifetime rule for SDK callers: keep a body as (pointer, HandleOf(pointer)) and test StillIs + Alive before every engine
// call on it; the engine frees bodies under us (far deactivation, world unload, a sunk ship's teardown).
#include "../engine/npc.h"
#include "../engine/scimitar/Entity.h"

namespace v2::sdk::entity {

using engine::npc::HandleOf;     // the entity's own handle (+0xC8) when it decodes back to the entity, else 0
using engine::npc::StillIs;      // the handle still decodes to this entity
using engine::npc::Alive;        // handle decodes and the component list (+0x60) is set
using engine::npc::Position;     // matrix translation (raw read)
using engine::npc::Facing;       // matrix row 1 x, y
using engine::npc::HumanOf;      // AIEntityHelper::GetHuman 013905A0
using engine::npc::BhvAi;        // BhvGenericNPC and its EntityAI (pure reads)
using engine::npc::ArchOf;       // BhvGenericNPC +0x14 & 0xFFFF (a class match, not an id)
using engine::npc::FighterType;  // FightDataItem +0x3C (FSRFighterType), < 0 unreadable
// Entity::SetIsHidden (0x0050EA80, fastcall(ent, 0, hidden); engine/scimitar/Entity.cpp). Game tick / own update.
inline void SetHidden(void* ent, int hidden) { ((::Entity*)ent)->SetIsHidden(hidden); }

// A body held across frames. Valid() is the check every engine call on it needs first.
struct Ref {
    void*    ent = nullptr;
    uint32_t handle = 0;
    static Ref Of(void* e) { return Ref{ e, e ? HandleOf(e) : 0u }; }
    bool Valid() const { return ent && handle && StillIs(handle, ent) && Alive(ent); }
};

}  // namespace v2::sdk::entity
