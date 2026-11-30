#pragma once
// sync/weather ([Coop] WorldWeather, default 0): the guest's weather follows the host's (engine/weather).
// - Host: its season's current and goal preset index (+ its sea's Beaufort level), wire::kWeather, 1 Hz.
// - Guest: its WorldAmbianceManager's random roll stays off (StopRandomTransition), and when its goal is not the host's
//   it posts the host's goal through the engine's own request (the mission action's route), at most every 2 s; the
//   first one jumps (no blend), the later ones blend.
// Not synced: the waves' phase (each copy integrates it from its own frame times, VisualOceanComponent +0x1168) and the
// time of day. Game tick only.
namespace v2::weather {
void Init();
}
