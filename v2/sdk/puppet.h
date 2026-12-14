#pragma once
// sdk::puppet - the remote player's body (engine/puppet.h): built from the player's cached builder + selector (with the
// partner's look when its resources are loaded here), added to the world behind the pad guard, driven on its own Human
// update by the copy drive (action alias / ratio / blends / overlay, optional nav replica). Game tick / own update only.
#include "../engine/puppet.h"
#include "spawn.h"

namespace v2::sdk::puppet {

using engine::puppet::Fail;
using engine::puppet::FailName;
using engine::puppet::InstallPadGuard;
// look and resources
using engine::puppet::Look;
using engine::puppet::LookUsed;
using engine::puppet::HeldResource;
using engine::puppet::BuilderReady;
using engine::puppet::WeaponLoad;
using engine::puppet::AskWeaponEntity;
using engine::puppet::WeaponLoadName;
using engine::puppet::OwnLook;
using engine::puppet::OwnBuilderId;
// lifecycle
using engine::puppet::Build;
// Pad-guard marker, World::AddEntity, place at pos; a placed puppet is noted in the spawn feed. Game tick.
inline bool AddToWorld(void* ent, const float pos[3]) {
    const bool ok = engine::puppet::AddToWorld(ent, pos);
    if (ok) spawn::Note(spawn::Made::Puppet, 0, 0, ent);
    return ok;
}
using engine::puppet::Remove;
using engine::puppet::HumanOf;
using engine::puppet::DupDepth;
using engine::puppet::LastGuardPad;
using engine::puppet::GuardCalls;
// drive
using engine::puppet::DriveState;
using engine::puppet::Drive;
using engine::puppet::BlendsOf;
using engine::puppet::NavTick;

}  // namespace v2::sdk::puppet
