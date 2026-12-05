#pragma once
// sync/smoke ([Coop] SmokeSync, 2026-12-05; the owner's bug 5: "smoke bombs do not sync/carry over between machines").
// Our player's smoke bomb is spawned by the engine's own SmokeBomb_Spawn (engine/smoke, 0x01462DB0) on our copy only, so the
// guards another copy simulates are never dazed and its player never sees the cloud. SmokeSync: each spawn whose thrower is
// our player goes to every peer as kSmoke {target pos}; a peer spawns the same smoke bomb at that point through the same
// function (the partner's puppet, else our player, gives the world), so the guards that copy owns are dazed natively there.
// The '[Smoke]' lines (throws, replays, dazes by owner) are the S-smoke oracle; the daze watch is observe-only.
namespace v2::smoke {
void Init();   // no-op unless [Coop] SmokeSync
#ifdef AC4COOP_DEVTOOLS
int DevThrow(void* player, float ahead, const float* at);   // pilot kCmdSmoke: our player throws a smoke bomb at `at` (x, y, z),
                                                            // or `ahead` m in front when at is null (0 = ok)
#endif
}
