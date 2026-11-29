#pragma once
// sync/owned (docs/v2/design/coop-model.md 3B, [Coop] Guards=2): guards owned per spawn key by one machine, replicas
// everywhere else, ownership moved by the ownership core (sync/owners) by distance with hysteresis.
namespace v2::owned {
void Init();   // no-op unless [Coop] Guards=2 and GuardKeyBind=1
}
