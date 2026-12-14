#pragma once
// sdk::drive - moving and animating a body.
//   copy drive: the matrix and the action alias / ratio written by us (engine/npc.h; on the body's own update).
//   drive::nav: the engine's own locomotion (engine/movesdk.h, movement SDK): CSrvNavigation for any Human, IHumanGround
//               intent for the local player only. Behind a signature gate: when it failed every call returns kNotReady.
// The remote player's full drive (action copy, overlay, retarget, nav replica) is sdk::puppet::Drive.
#include "../engine/movesdk.h"
#include "../engine/npc.h"

namespace v2::sdk::drive {

using engine::npc::Drive;          // Entity::SetGlobalMatrixInternal
using engine::npc::PlayAlias;      // SetTargetAction on the primary layer
using engine::npc::CurrentAlias;
using engine::npc::CurrentRatio;
using engine::npc::Freeze;         // layer-0 time scale 0, persistence ALWAYS
using engine::npc::SetRatio;

namespace nav {
using engine::movesdk::Result;
using engine::movesdk::kNotReady;
using engine::movesdk::kNoTarget;
using engine::movesdk::kSkipped;
using engine::movesdk::kDone;
using engine::movesdk::Speed;
using engine::movesdk::Vec4;
using engine::movesdk::Gate;             // init thread, once
using engine::movesdk::Ready;
using engine::movesdk::NavService;
using engine::movesdk::NavStart;
using engine::movesdk::NavLocate;
using engine::movesdk::NavigateTo;
using engine::movesdk::GroundInterface;  // local player only
using engine::movesdk::GroundIntent;     // local player only
using engine::movesdk::Stats;
using engine::movesdk::Counters;
}  // namespace nav

}  // namespace v2::sdk::drive
