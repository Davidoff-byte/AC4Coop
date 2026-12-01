#pragma once
// sync/owned (docs/v2/design/coop-model.md 3B, [Coop] Guards=2): guards owned per spawn key by one machine, replicas
// everywhere else, ownership moved by the ownership core (sync/owners) by distance with hysteresis.
#include <cstdint>

namespace v2::owned {
void Init();   // no-op unless [Coop] Guards=2 and GuardKeyBind=1

// Tick only (phase 3E, sync/hitfx): the NetId of a guard body here (0 = none) and whether this machine owns it; the body
// here of a NetId (null = none).
uint32_t NetIdOf(void* ent, bool* owner);
void*    BodyOf(uint32_t netId);
}
