#pragma once
// sdk::ai - NPC control (engine/npc.h; engine calls, receipts and the measured runs are written there). Threads: Scan /
// Bodies on the game tick; Take / Release / Kill / Die / DeadContext / HoldDead on the body's own update; the life hook
// filter on any thread.
#include "../engine/deadctx.h"   // v2::deadctx: DeadContext's result codes (pure)
#include "../engine/npc.h"

namespace v2::sdk::ai {

// finding bodies
using engine::npc::Guard;
using engine::npc::Body;
using engine::npc::IsFighterRole;
using engine::npc::Scan;               // host: humans with an AI health service near any centre
using engine::npc::Bodies;             // guest: candidate bodies near a point
using engine::npc::AnimalScanStages;
using engine::npc::LaneExtent;
using engine::npc::CountRole;
using engine::npc::SetAnimalBodies;

// awareness
using engine::npc::Aware;
using engine::npc::AwarenessOf;

// control
using engine::npc::Take;               // behaviour off, m_DriveEntity off
using engine::npc::Release;            // behaviour on, m_DriveEntity on

// health and death
using engine::npc::LifeFilter;
using engine::npc::InstallLifeHook;
using engine::npc::HealthService;
using engine::npc::PlayerHealthService;
using engine::npc::Life;
using engine::npc::MaxLife;
using engine::npc::SetLifeOwned;
using engine::npc::SetLifeLikeCombat;
using engine::npc::Kill;
using engine::npc::Die;                // the engine's Ground -> Dead switch (ReplicaDie)
using engine::npc::DeadContext;        // Ground -> Dead context, Dead state 2 (ReplicaDieContext)

// action hold (a held body refuses engine action requests that are not ours)
using engine::npc::InstallActionHold;
using engine::npc::HoldDead;
using engine::npc::UnholdAc;
using engine::npc::HoldStats;
using engine::npc::HoldCounters;
using engine::npc::HoldBlocked;

}  // namespace v2::sdk::ai
