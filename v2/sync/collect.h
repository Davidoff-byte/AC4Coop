#pragma once
// sync/collect: chests and collectibles for both players ([Coop] SharedCollect, default 0; docs/v2/design/shared-collect.md),
// and the log-only probe that maps them live ([Log] CollectProbe). engine/collect has the RE.
namespace v2::collect {
void Init();   // init thread
}
