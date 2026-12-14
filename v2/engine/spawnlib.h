#pragma once
// Engine layer: replica bodies through the engine's own SpawningManager (coop-model.md 3A "replica spawn"), the NPC path
// of v1's SpawnLib (src/spawn_lib.cpp; measured 2026-11-28 run T8: 27/27 follow builds, each 31-32 ms). Never by
// cloning: clones share sub-objects with their source and crash the world unload (ops/evidence/fast-travel-crash-*).
//
// Library: every NPC spawn the engine submits itself (engine/spawnkey rings: spec, owner, ctx), with the body class it
// built (learned from its bodies). A build replays one such spec: sub_569560(spec, owner, ctx, 0, 0) (cdecl; factory
// 0x00F72ED0 -> source setter 0x0079C6C0 -> SpawningRequest::Spawn 0x0079B8D0), on the game tick, with v1's checks right
// before it: the spec and owner still have their vtables (VirtualQuery-backed reads), the params are NPC / Character
// (0x026FD610 / 0x026FD4F0), the spec is armed (+0x1C holds an object whose vtable is in .rdata and vt[2] in .text: v1
// AV 0x6B3CE3 otherwise) and its current request (+0x3C) is not in flight (state 1/2). The real owner is kept (v1: NPC
// owners keep it; the private owner is a naval-only fix). The body appears at the spec's own point; the caller drives it.
// Hooks (here): the spec dtor body 0x00501DF0 (a queued request of ours on a dying spec is moved to a live armed spec of
// the same kind, v1 AV 0x69D0A5) and the request dtor body 0x0079C640 (our request leaving). Both read memory only.
#include <cstdint>
#include "../sync/shipstate_wire.h"

namespace v2::engine::spawnlib {

bool Install();                                  // init only, after spawnkey::Install
bool Installed();
void Tick(uint64_t nowUs);                       // game tick: library update, at most one submit per 1.5 s, timeouts
// Game tick: ask for one body of this class (key: a spawn-key hint for the spec; 0 = any of the class) for `tag`. At most 2
// tries per tag per 60 s and 16 queued. false = refused (no spec of that class known, throttled, or full).
// ftype (npc::FighterType, [Coop] FighterType): 2..11 = only a spec whose bodies had that type or an unknown one (-1 = no gate).
bool Want(uint16_t arch, uint64_t key, uint32_t tag, int8_t ftype = -1);
bool Pending(uint32_t tag);                      // queued or in flight
// Game tick: one of our finished builds (the body exists in the world; its class may still differ: the caller checks).
bool TakeBuilt(uint32_t* tag, void** ent);

struct Stats { uint32_t lib, libArch, wants, refusedNoSpec, refusedThrottle, fired, submitFail, built, timeouts, badSpec,
               unarmed, busy, dying, redirected, redirectFail, reqGone, fallback, blobSkipped,
               placeNull, tryCap; };   // tryCap: Want refused by the 2-tries-per-tag-per-60-s cap (of refusedThrottle)   // placeNull: PlaceNullGuard refused to place a null entity (would have crashed)   // fallback: another fighter class
Stats Get();
// World changes (tick::WorldGen moved on): in-flight builds dropped (fly) and finished records never handed out (done),
// because their bodies belonged to the old world. The Take functions only ever return bodies of the current world.
struct Stale { uint32_t fly, done; };
Stale GetStale();
uint32_t TypeFallbacks();   // [Coop] FighterTypeFallback: replica builds from a spec of another fight type

// ---- ship replay (phase 4a; v1 src/ship_spawn_replay.cpp + the ship path of src/spawn_lib.cpp, evidence
// docs/evidence/spawn-lib-2026-11-28.md: T8 7/7, T15 at sea, late restore A/B old-ship jumps 4/4 -> 0/4) ------------------
// Library: the engine's AI ship submits (params AI SpawnShipParams 0x0270A538, owner the naval owner 0x02708E80), the
// guest's declined ones included (spawnkey records a submit before the decline), with the class learned from their
// builds (entity +0x9C; 0 = not built here yet). A build replays one: newest valid, armed, not-in-flight spec of the
// class, else of unknown class (v1 SpawnLibPickShip). The class is not fixed per spec, so the built class may differ.
// v1's fixes, all kept:
//   - a PRIVATE naval owner (a copy of vtable 0x02708E80 with the adoption / loss notices [4]-[8] [10] [11] and the dtor
//     [17] as no-ops and [19] = 1): the engine's owner never adopts our ships (v1 T3 AV 0x1C27B25) and never lists our
//     requests (AV 0x1425954); the request carries the real owner only between the submit and its build, because the
//     naval builder builds at once only for it (sub_199D1F0), and the build observer swaps it back before any callback;
//   - the slot borrow: the spec's single current-request slot (+0x3C) gets its old request back in the private owner's
//     adoption callbacks [4] / [10] (late restore: else the old request's ship jumps to the spawn point, ~775 m), or 3 s
//     after an unbuilt submit;
//   - our requests (queued and built: [19] = 1 hands built ones back to the client, which reads req -> spec) are re-pointed
//     to a live armed ship spec when theirs dies (v1 AV 0x69D0A5 / 0x198F274), unless the request owns its spec (+0x31).
// game tick: one AI ship of class cls for tag (a host ship NetId). [Coop] ShipLook: with look, the replay clone gets the
// host's template and row selection when both are resident here (SetAiLook), else it builds by class as before.
bool WantShip(uint32_t cls, uint32_t tag, const shipwire::Look* look = nullptr);
bool ShipPending(uint32_t tag);
void SetShipAvoid(const float pos[3], float radiusM);   // game tick: prefer specs that spawn farther than this from pos
bool TakeBuiltShip(uint32_t* tag, uint32_t* cls, void** ent);   // game tick: one of our ship builds (cls = built class)
// Phase 4b-E (docs/v2/evidence/ghost-lifecycle-2026-11-30.md section B): a Jackdaw built by the engine's own spawner. A
// learned AI ship spec is cloned as for a replay, and the clone's SpawnShipParams (vt 0x0270A538) gets the player ship's
// template: sub_469CC0(params, &hc) (the engine's own setter, 0x01309628 in sub_13094F0; it copies hc into params+0xC /
// +0x10 with both refcounts and drops the customisation at +0x14) with hc = *(PSM+0x48C), PSM = *0x04DEEDDC. The built
// entity goes to TakeJackdaw, never to the AI-ship binding. Game tick.
bool  WantJackdaw(uint32_t tag);
void* TakeJackdaw(uint32_t* tag);
uint32_t JackdawReady();   // game tick: the tag of the finished Jackdaw waiting for TakeJackdaw (0 = none); does not take it
// [Coop] PeerShipLook (docs/v2/design/ghost-appearance.md): the template step above frees and clears params+0x14 (the
// RowSelector that picks the Jackdaw's parts; sub_469CC0 0x00469CEB / 0x00469D02); the engine's player path then sets its
// own (0x01309671). For a Jackdaw build, `fn(tag)` may return a fresh engine RowSelector (engine/shiplook MakeSelector):
// it goes to params+0x14 the same way, and the build's template step copies it into params+0x3C (sub_46D6F0 0x0046D8B7).
// Game tick. nullptr = none (the ghost builds with no selector, as before).
using JackLookFn = uintptr_t (*)(uint32_t tag, uint32_t* hash);
void SetJackLook(JackLookFn fn);
// The last Jackdaw build's read-back: the keys of the RowSelector the engine copied into the clone's params+0x3C, read at
// the build job (OnBuiltJob, the request still owns its clone). seq counts Jackdaw builds; n -1 = unreadable. Game tick.
struct JackReadback { uint32_t seq = 0, tag = 0, setHash = 0; void* ent = nullptr; bool selSet = false; int n = -1; uint32_t keys[52] = {}; };
const JackReadback& LastJackReadback();
// [Coop] PeerShipLook: read the ghost's selector at the entry of the SpawningParams build sub_46D8E0 (the engine empties it
// before the built callback). Init only; read-only detour.
bool     InstallLookReadback();
struct ShipStats { uint32_t lib, libCls, wants, noSpec, throttle, gaveUp, fired, submitFail, built, classMiss, timeouts, badSpec, unarmed, busy,
                   ownerSwap, ownerSwapMiss, lateRestore, bwRestored, bwKept, bwEarly, redir, redirFail, redirOwned, infLive,
                   infDead, reqDtor, adopt4, adopt10, released19,
                   declSlot,                              // picks of a spec whose slot holds a request we declined (idle)
                   busy1, busy2, busyBad, busyOther,
                   bwRestoredDecl,                        // late restores of a request we declined (state 1)
                   nearSpawn,
                   cloneFail; };                          // private spec clones refused (source/container/clone checks)                          // picks whose learned spawn point was inside the avoid radius (no far one)   // refused busy picks by the slot request's state (1, 2, not ours, other)
ShipStats GetShips();

// ---- [Coop] ShipLook (docs/v2/design/ship-sync.md) ---------------------------------------------------------------------
// Every AI ship build (SpawnShipParams vt 0x0270A538) on this copy, read at sub_46D8E0: the template id (params+0x88), the
// builder id (params+0x4C = selector +0x3C's +0x10), the selector's group-tag keys, and the built entity it returned.
struct BuiltLook { void* ent = nullptr; uint64_t tplId = 0, selId = 0; int n = -1; uint32_t keys[shipwire::kMaxKeys] = {}; uint16_t c8 = 0, c14 = 0; };
bool EnableLookCapture();               // init: installs the read-only build detour (shared with PeerShipLook)
bool TakeBuiltLook(BuiltLook* out);     // game tick: one captured build (64-entry ring; full = dropped and counted)
struct LookStats { uint32_t captured, dropped, replaySet, replayMiss; };
LookStats GetLookStats();

}  // namespace v2::engine::spawnlib
