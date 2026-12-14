#pragma once
// The co-op SDK (docs/v2/design/coop-sdk.md): the one API the sync layer (v2/sync) uses to reach the engine.
//
//   sdk::world    the current world, the local player, ground probe, pause and frame counters     (sdk/world.h)
//   sdk::entity   identity and liveness of any body: handle, still-is, alive, position, facing    (sdk/entity.h)
//   sdk::spawn    every way a body appears: NPC replicas, AI ships, Jackdaws (spawn library), the
//                 spawn key of any built body (spawn::keys), world objects (spawn::object)         (sdk/spawn.h)
//   sdk::puppet   the remote player's body: build, look, weapons, add/remove, the copy drive      (sdk/puppet.h)
//   sdk::ai       NPC control: scan, take / release, health and kills, death context, action hold (sdk/ai.h)
//   sdk::drive    moving and animating a body: matrix, action alias / ratio, the engine's own
//                 navigation and ground intent (drive::nav)                                        (sdk/drive.h)
//   sdk::avatar   the local player's pose / animation capture and action controllers              (sdk/avatar.h)
//   sdk::coop     co-op classes: a body becomes CoopHuman / CoopAnimal, the engine calls its update  (sdk/coop.h)
//   sdk::math     transforms and quaternions (pure)                                                (sdk/math.h)
//   sdk::naval    ships, naval rules, damage stages, broadsides, Jackdaw look, ship PvP, forts      (sdk/naval.h)
//   sdk::combat   fight hits, stimuli / sight, hit FX, assassinations, darts, smoke, coordinators  (sdk/combat.h)
//   sdk::player   gear, items, saves, rewards, notoriety, collectibles, mission, travel, map icons,
//                 factions                                                                         (sdk/player.h)
//   sdk::crowd    civilians: the herder keep and the crowd load radius                             (sdk/crowd.h)
//   sdk::env      weather and time of day                                                          (sdk/env.h)
//
// The first eight are curated: each name is listed, grouped by what a co-op feature does with it. The last five give
// each engine module as a sub-namespace (sdk::naval::ship is engine::ship) until they are curated the same way.
//
// Rules (ARCHITECTURE.md R1/R2/R7 carried over): every entry keeps the thread contract written on it in its engine module
// (mostly: the game tick or the body's own update); no SEH around engine calls; engine reads through mem::Read. Each SDK
// name is the engine module's own function (a using-declaration), so moving a caller onto the SDK changes no machine code:
// tools/text_identity.py proves it per migration (the ASI's .text is byte-identical before and after).
//
// The layering is a gate: tools/sdk_layer_gate.py fails when a sync file includes an engine header that is not on its
// allowlist (tools/sdk_layer_allow.txt). The allowlist only shrinks: a domain moves into the SDK, its lines go.
//
// Binary: AC4BFSP.exe 1.08 only (BuildGate). AC4BFMP.exe is not covered by any SDK entry.
#include "ai.h"
#include "coop.h"
#include "avatar.h"
#include "combat.h"
#include "crowd.h"
#include "drive.h"
#include "entity.h"
#include "env.h"
#include "math.h"
#include "naval.h"
#include "player.h"
#include "puppet.h"
#include "spawn.h"
#include "world.h"
