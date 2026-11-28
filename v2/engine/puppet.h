#pragma once
// Engine layer: the remote player's body (docs/v2/design/phase2-foot.md). A port of v1 Phase1::TrySpawnPuppet
// (src/phase1.cpp:721-857 at v1-final), DespawnPuppetDeferred (3748-3766), GuardPoi::LeaveFightBeforeDespawn
// (guard_poi.cpp:509-528) and the GetUnusedPadID guard (phase1.cpp:19418-19461). Game tick only (R1), no SEH around
// the engine calls (R2): a fault here crashes the game and crash_ctx records it (the v1 fault was swallowed and never
// diagnosed, docs/evidence/puppet-spawn-fault-2026-11-22.md).
// Engine calls (decomp/units.json): LoadingManager::IsLoading 00A26F70, DuplicationManager::Begin 00A2D5A0 / End
// 00A2F320, RowSelector::Duplicate 007A3BD0, EntityBuilder::BuildEntityWithSelector 005FAC00, World::AddEntity 0070E860,
// World::RemoveEntity 0070E880, FightManager RemoveFighter 0161F420; hook PlayerPadManager::GetUnusedPadID 00744CF0.
#include <cstdint>

namespace v2::engine::puppet {

enum class Fail : uint8_t { None, NoWorld, NoPlayer, WhiteRoom, Loading, NoBuilder, NoSelector, DupFailed, BuildFailed };
const char* FailName(Fail f);

bool  InstallPadGuard();                                      // init: hook GetUnusedPadID
void* Build(Fail& why);                                       // a body from the player's cached builder + selector
bool  AddToWorld(void* ent, const float pos[3]);              // pad-guard marker, World::AddEntity, place at pos
void  Remove(void* ent);                                      // RemoveFighter when it is a fighter, World::RemoveEntity
int   DupDepth();                                             // this thread's duplication depth (-1 none, -2 unreadable)
int   LastGuardPad();                                         // the pad slot the guard last forced (-1 none)
uint32_t GuardCalls();

}  // namespace v2::engine::puppet
