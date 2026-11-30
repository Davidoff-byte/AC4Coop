#pragma once
// sync/worldtime ([Coop] WorldTime, default 0; phase 6): the guest's time of day follows the host's (engine/weather
// TimeOfDay / SetTimeOfDay; a port of v1 TimeOfDaySync, src/world_sync.cpp).
// - Host: its hours, wire::kWorldTime, 1 Hz.
// - Guest: one compare per received value (its clock runs between them; re-applying an old value every frame would drag
//   it back); when it differs by more than 0.05 h on the 24 h circle it takes the host's through the engine setter.
// Game tick only.
namespace v2::worldtime {
void Init();
}
