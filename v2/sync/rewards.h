#pragma once
// sync/rewards ([Coop] SharedRewards, default 0; docs/v2/design/shared-rewards.md): the engine's own naval rewards for both
// players when they fight a ship together. "Together": the copy's own player hit that ship within SharedRewardsWindowSec
// (engine/pvp keeps our own last hit per ship; host: its streamed AI ships, guest: its bound hulls).
//  - SINK: the reward is the floating supply / survivors the sinking ship drops (engine/rewards). The engine drops them on
//    a copy only when the ship's last attacker is none or that copy's own ship. With Naval, a host ship sunk by the
//    guest's relayed hit has the guest's ghost as its attacker, so the host's copy dropped nothing. Here the host's copy
//    (any copy) treats a partner's ghost as itself for the drop gate when its own player hit the ship within the window;
//    the engine's own roll and drop then run. Each copy rolls and drops on its own; a drop state runs once per sink, so
//    one copy never gets a ship's drop twice. (The guest's bound hulls never have an attacker, so its gate always passed.)
//  - CAPTURE: the boarding copy's engine gives the captured ship's plunder (engine/rewards tap). The items go to the
//    partner (wire kReward: seq, items), which gives each one through the same engine give (sub_17F1310) when its own
//    player hit that ship within the window. Each (sender, seq) is applied at most once. Needs [Coop] Boarding to name
//    the ship (sync/ships LocalBoardingNetId); otherwise the plunder is not shared.
// Logs: "[Rewards] gate ..." per drop-state enter, "[Rewards] plunder ..." per capture sent / received, 5 s stats.
// DevTools: Dev.RewardHostHitSec (the host hits every other target the guest engages: the sink rule's two arms),
// Dev.RewardPlunderTestSec (a synthetic plunder of 100 reales from each copy, sent twice: the relay, rule and dedup).
// Game tick only (the gate policy: any thread, atomics only).
#include <cstdint>

namespace v2::rewards {
void Init();
}
