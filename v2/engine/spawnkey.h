#pragma once
// Engine layer: the spawn key of a body (coop-model.md R-own-1). Port of v1's SpawnKeyBind capture
// (src/spawn_census.cpp: DetFac 238-251, DetR 193-201, DetSet 265-274, SpawnPoint 431-453, KeyOf 569-573,
// SpawnKeyNoteReq/Ent 766-794; measured 2026-11-25: static spawn points equal on two copies 68/69, 12/12 guards bound by
// key at 0.0 m, docs/evidence/spawn-manager-2026-11-25.md s5/s7).
//
// The engine's submit (sub_569560) does: req = factory(ctx, spec) (0x00F72ED0, thiscall, retn 8) -> source setter ->
// SpawningRequest::Spawn(req) (0x0079B8D0); the built body reaches sub_5BC470(client, req, ent) (called at 0x5C57A9).
// The key comes from the spec's static spawn point: pos params = spec+0x28 (vt 0x01E5F428), local xyz at +0x10, anchor
// handle at +0x30, anchor entity = *handle; a parentless anchor (+8 == 0) of class Entity (vt 0x01E4CE90) gives the world
// point local x matrix (rows +0x10/+0x20/+0x30, translation +0x40), and the key is that point on a 0.5 m grid:
//   (class + 1) << 60 | (qx & 0xFFFFF) << 40 | (qy & 0xFFFFF) << 20 | (qz & 0xFFFFF)   (v1: 0x53 << 56 over qx; v2 static = class 0)
// It names a spawner spec's spawn point, not an individual: several bodies from one spec share it (v1 host command
// spawns: 28 on one key). Ship-anchored crews (anchor vt 0x01E4A128) are kind 4 and get no key here (phase 5).
//
// Threads: the three detours run on whatever thread spawns (job threads included). They only read memory (mem::Read)
// and write lock-free rings; no engine call, no logging, no config (R2). The game tick drains the rings (Drain) and is
// the only reader of the table.
#include <atomic>
#include <cstdint>

namespace v2::engine::spawnkey {

enum Kind : uint8_t {
    kNoPos = 0,        // no static position params (vt 0x01E5F428) on the spec
    kStatic = 1,       // parentless Entity anchor: keyed
    kParent = 2,       // the anchor has a parent: frame not read
    kNoAnchor = 3,     // no anchor entity
    kOtherAnchor = 4,  // a parentless anchor of another class (ship crews: EntityGroup 0x01E4A128)
};

bool Install();        // init only: the three hooks (false = not installed, logged by HookManager)
// [Coop] ClientLookupGuard (crash 0x005BC9F8): the spawn client's request-by-entity lookup sub_5BC9D0, re-implemented
// with a skip for a request whose entity handle (req+0x34) is null or unreadable. Init only; the lookup runs on any thread.
struct LookupSkip { uintptr_t client, req, h; uint32_t clientVt, vt, owner, ownerVt, spec, state, type; uint8_t owns; };
bool InstallLookupGuard();
uint32_t LookupSkipped();
bool NextLookupSkip(LookupSkip* out);   // game tick: the skipped requests' fields, oldest first (a ring of 16)
bool Installed();
void Drain();          // game tick, every tick before lookups: rings -> table; a new world generation clears the table
// Game tick: the key of a body built through a spawn request in this world generation. false = no record (built before
// the hooks, by another path, or overwritten); *kind says why a recorded body has key 0.
bool Of(void* ent, uint64_t* key, uint8_t* kind, uint32_t* seq = nullptr);   // seq: the build order in this process

// Keys: (class + 1) << 60 | x, y, z of the spawner's point on a 0.5 m grid (20 bits each, signed). Near: same class and
// every axis within `cells` cells (a point on a cell edge lands in either neighbour on two copies).
bool Near(uint64_t a, uint64_t b, int cells = 1);
void PointOf(uint64_t key, float out[3]);
int  ClassOf(uint64_t key);   // 0 static, 1 volume, 2 blob, 3 navtarget, 4 base

// For engine/spawnlib (game tick): the engine's spawn submits and built bodies in order (each reader keeps its cursor),
// and the tag around spawnlib's own submit (its request is the factory's return on this thread).
struct SubmitRec { uintptr_t req, spec, owner, ctx; uint64_t key; uint8_t kind, ours; };
struct BuiltRec  { uintptr_t req, ent, spec; uint32_t gen; };
int       ReadSubmits(uint32_t* cursor, SubmitRec* out, int cap);
int       ReadBuilt(uint32_t* cursor, BuiltRec* out, int cap);
void      SetOurSubmit(bool on);
// Phase 4a: while *on is non-zero the engine's own naval spawn requests are declined (sync/ships, guest).
void      SetNavalDecline(std::atomic<int>* on);
uint32_t  NavalDeclined();
// One of the last 512 requests declined here (it stays in its spec's current-request slot at state 1, inert; see .cpp).
bool      WasDeclined(uintptr_t req);
uintptr_t TakeOurRequest();
// Phase 4a ship replay (engine/spawnlib), set once at init. Both run inside the detours, so they may only read memory,
// write their own lock-free or spin-guarded tables, and never call the engine, log or read config:
//   ours:  our own submit's request, from the factory detour on the submitting thread, before SpawningRequest::Spawn
//          queues it (so before any build of it);
//   built: every built body, from the entry of sub_5BC470 on the manager job thread, before the owner callbacks.
using OurReqFn = void(*)(uintptr_t req);
using BuiltFn  = void(*)(uintptr_t req, uintptr_t ent);
void      SetObservers(OurReqFn ours, BuiltFn built);

struct Stats { uint32_t fac, req, reqKeyed, reqOther, built, builtNoReq, table, overwrites, clears;
               uint32_t cls[6];      // requests by position class: static, volume, blob, navtarget, base, none/unknown
               uint32_t kind[5]; };  // requests by Kind
Stats Get();

}  // namespace v2::engine::spawnkey
