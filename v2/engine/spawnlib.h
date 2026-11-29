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

namespace v2::engine::spawnlib {

bool Install();                                  // init only, after spawnkey::Install
bool Installed();
void Tick(uint64_t nowUs);                       // game tick: library update, at most one submit per 1.5 s, timeouts
// Game tick: ask for one body of this class (key: a spawn-key hint for the spec; 0 = any of the class) for `tag`. At most 2
// tries per tag per 60 s and 16 queued. false = refused (no spec of that class known, throttled, or full).
bool Want(uint16_t arch, uint64_t key, uint32_t tag);
bool Pending(uint32_t tag);                      // queued or in flight
// Game tick: one of our finished builds (the body exists in the world; its class may still differ: the caller checks).
bool TakeBuilt(uint32_t* tag, void** ent);

struct Stats { uint32_t lib, libArch, wants, refusedNoSpec, refusedThrottle, fired, submitFail, built, timeouts, badSpec,
               unarmed, busy, dying, redirected, redirectFail, reqGone, fallback, blobSkipped,
               placeNull; };   // placeNull: PlaceNullGuard refused to place a null entity (would have crashed)   // fallback: another fighter class
Stats Get();

}  // namespace v2::engine::spawnlib
