#pragma once
// sync/pausebeat ([Coop] PauseBeat): a copy whose world is paused (the world map, a menu) keeps telling its peers so, from
// the net thread, because its game tick (and every stream it sends) stops while paused. The signal is the engine loop's
// own pass counter still moving while our tick has stopped (engine/world EngineFrames; docs/v2/evidence/pause-2026-12-08.md),
// never the silence alone: a hung copy's loop stops too and it sends no beat, so S-link L6 can still tell a hang.
namespace v2::pausebeat {

void Init();   // init thread (after net::Start)

}  // namespace v2::pausebeat
