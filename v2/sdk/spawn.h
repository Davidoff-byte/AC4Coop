#pragma once
// sdk::spawn - every way a body or object appears, through the engine's own pipelines.
//
//   sdk::spawn          the spawn library (engine/spawnlib.h): NPC replicas and AI ships replayed from the engine's own
//                       spawner specs, Jackdaws built by the engine's spawner, ship look capture. Never by cloning a
//                       body (clones share sub-objects: fast-travel-crash evidence). Game tick.
//   sdk::spawn::keys    the spawn key of a body built through a spawn request (engine/spawnkey.h): the semantic id that
//                       is equal on every machine (coop-model.md R-own-1). Detours read memory only; Drain / Of on the
//                       game tick.
//   sdk::spawn::object  any other world object (engine/objsdk.h, object SDK): Instantiate a template entity, place it,
//                       World::AddEntity; RemoveFromWorld. Behind a signature gate (kNotReady when it failed). Game tick.
//   The remote player's body is sdk::puppet (its own builder + selector path).
#include "../engine/objsdk.h"
#include "../engine/spawnkey.h"
#include "../engine/spawnlib.h"

namespace v2::sdk::spawn {

// ---- spawn library ----
using engine::spawnlib::Install;            // init only, after keys::Install
using engine::spawnlib::Installed;
using engine::spawnlib::Tick;               // game tick; once per frame whoever calls it first
// NPC replicas
using engine::spawnlib::Want;
using engine::spawnlib::Pending;
using engine::spawnlib::TakeBuilt;
using engine::spawnlib::Stats;
using engine::spawnlib::Get;
using engine::spawnlib::TypeFallbacks;
// AI ships
using engine::spawnlib::WantShip;
using engine::spawnlib::ShipPending;
using engine::spawnlib::SetShipAvoid;
using engine::spawnlib::TakeBuiltShip;
using engine::spawnlib::ShipStats;
using engine::spawnlib::GetShips;
// Jackdaws
using engine::spawnlib::WantJackdaw;
using engine::spawnlib::TakeJackdaw;
using engine::spawnlib::JackLookFn;
using engine::spawnlib::SetJackLook;
using engine::spawnlib::JackReadback;
using engine::spawnlib::LastJackReadback;
using engine::spawnlib::InstallLookReadback;
// ship look capture
using engine::spawnlib::BuiltLook;
using engine::spawnlib::EnableLookCapture;
using engine::spawnlib::TakeBuiltLook;
using engine::spawnlib::LookStats;
using engine::spawnlib::GetLookStats;

namespace keys {
using engine::spawnkey::Kind;
using engine::spawnkey::kNoPos;
using engine::spawnkey::kStatic;
using engine::spawnkey::kParent;
using engine::spawnkey::kNoAnchor;
using engine::spawnkey::kOtherAnchor;
using engine::spawnkey::Install;
using engine::spawnkey::Installed;
using engine::spawnkey::InstallLookupGuard;
using engine::spawnkey::LookupSkip;
using engine::spawnkey::LookupSkipped;
using engine::spawnkey::NextLookupSkip;
using engine::spawnkey::Drain;
using engine::spawnkey::Of;
using engine::spawnkey::Near;
using engine::spawnkey::PointOf;
using engine::spawnkey::ClassOf;
using engine::spawnkey::SubmitRec;
using engine::spawnkey::BuiltRec;
using engine::spawnkey::ReadSubmits;
using engine::spawnkey::ReadBuilt;
using engine::spawnkey::SetOurSubmit;
using engine::spawnkey::SetNavalDecline;
using engine::spawnkey::NavalDeclined;
using engine::spawnkey::HerderPassed;
using engine::spawnkey::TakeOurRequest;
using engine::spawnkey::OurReqFn;
using engine::spawnkey::BuiltFn;
using engine::spawnkey::SetObservers;
using engine::spawnkey::Stats;
using engine::spawnkey::Get;
}  // namespace keys

namespace object {
using engine::objsdk::Result;
using engine::objsdk::kNotReady;
using engine::objsdk::kFailed;
using engine::objsdk::kDone;
using engine::objsdk::Gate;              // init thread, once
using engine::objsdk::Ready;
using engine::objsdk::Instantiate;
using engine::objsdk::SetPosition;
using engine::objsdk::AddToWorld;
using engine::objsdk::RemoveFromWorld;
using engine::objsdk::Spawn;             // Instantiate + SetPosition + AddToWorld
using engine::objsdk::WorldOf;
using engine::objsdk::MemberCount;
using engine::objsdk::Position;
using engine::objsdk::ClassName;
using engine::objsdk::Components;
using engine::objsdk::HasComponent;
}  // namespace object

}  // namespace v2::sdk::spawn
