# v2 step 3C (combat by ownership): evidence log, 2026-11-29

Plan: `docs/v2/design/coop-model.md` 3C (R-own-4/5/6). Build: `[Coop] Guards=2, GuardKeyBind=1, ReplicaSpawn=1,
OwnCombat=1`, Avatar=2. Scenario: `tools/scenarios/S-combat-own.ps1` (oracle pre-registered in its header) with
`combat_own_rig.ps1` and `tools/combat_own_judge.py`. Havana checkpoint save, two copies on this PC, DevTools asi.

What 3C adds in `sync/owned`:
- **Engagement:** our player's hit on a replica within 8 m, or its fight focus on one, sends an engagement claim; a
  guard we own is latched while our player fought it within 12 s.
- **Seeding:** a guard we got that way is seeded from our player. Stimuli 8 (sight) and 257 (fight trigger) go out on
  the tick, then `EnterFight` toward our player runs on the guard's own update.
- **Core:** `Table::GiveTo` lets an owner hand a guard away on its own decision (unit test `owners_give_to`).

| run | time | result | notes |
|---|---|---|---|
| 1 | 14:15-14:17 | INVALID (V: 0 engage lines on the guest) | the guest's pad taps did nothing: its window was not in front and `[Pilot] KeepFocus=0`. **Phase H (the host provokes) worked end to end:** the host's player focused a guest-owned guard, made one engagement claim, got the guard, seeded it (stimuli sent, `EnterFight ok`) and took 7 hits from 4 attackers. Fix: the scenario sets `Pilot.KeepFocus=1`. |
| 2 | 14:20-14:22 | FAIL (C2, L) | **The hand-over passed.** The guest's player focused host-owned guard `0x16`, sent one engagement claim, and the guest owned it 0.04 s later (C1). The host's copy became a replica 0.03 s later (C4), with 1 role change (C3) and 0 keys owned on both copies (C5). **C2 failed:** the guard was already fighting when seeded, focused the guest's player ~1.5 s (41 ticks), posted 6 FightDamageEvents to it, 0 of them hits. **L failed (L6, a 5 s presence stall):** the host's player was killed in control phase H (7 hits from 3 guards) and its checkpoint reload stalled its STATE for ~6 s. The plan allows that reload; this scenario's L did not implement the exception. R-own-7 worked meanwhile: the host's unloaded guards went to the guest. Next: log each engaged guard's path and focus every second; phase H shortened (4 attacks, 8 s). |
| 3 | 14:26-14:29 | INVALID (V: no engage on the guest) | S-link PASS (shorter phase H: the host lived). The guest's pad taps near the calm soldier engaged no guard (no focus, no hit), and neither did the host's in phase H. Pad provocation engaged a guard in 1 of 3 runs. Rig change: the guest first hits its own body of the target guard with the engine's damage call (`pilot lifehit`, 5 life), the same hit-on-a-replica path a blow takes (SetLife hook, within 8 m), then the pad attacks. Oracle unchanged. |
| 4 | 14:31-14:33 | FAIL (C2: 1 hit) | **First native fight on the guest.** The guest's `lifehit` on its replica of guard `0x16` was blocked by the SetLife hook (life 36 -> 36) and became engagement by hit. Guest owner after 0.04 s (C1); C3, C4, C5, L pass. The seed sent both stimuli and `EnterFight` succeeded. The guard then went into fight path 163 focused on the guest's player, closed in from 7.5 to 1.3 m, attacked (path 173) and **hit the guest's player 3.1 s after the hand-over**. After that it sat at 0.8 m in path 163/323 for ~20 s, focused on the guest's player, with no further hits. The guest's player had left combat after its 10 taps (local path 1/3/5 from ~176 s). Reading (UNVERIFIED): the FightManager grants attack tokens only while the target is in a fight stance (`sub_161ED30`, `fightmanager.md`). Rig change: the guest keeps fighting through the window (30 attacks, 0.7 s apart). Oracle unchanged. |
