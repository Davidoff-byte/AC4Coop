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
| 5 | 14:38-14:40 | FAIL (C2) | The guest attacked continuously (30 taps). It engaged 3 host guards: `0x16` by hit, `0x1C` and `0x1B` by focus. All 3 went to the guest within 0.04 s; C1, C3, C4, C5 and L pass. **`0x1C` and `0x1B` fought natively** (path 3/26 -> 163/167 -> 163/173 focused on the guest's player), and owned guards landed 2 hits; `0x1C` hit 2.9 s after its hand-over. **`0x16` never entered a fight:** `EnterFight` returned ok, but its path read 0/0 for 12 s. So a released replica body sometimes does not restart its fight state machine (in run 4 it did, after 1 s). The bot-driven guest kept dropping out of combat (local path back to 1/3/5 between bursts). C2 (>= 3 hits by the first engaged guard within 25 s) is not met in runs 2-5. |
| arm 0 | 14:41-14:43 | **PASS (negative control)** | `OwnCombat=0`, same choreography. No engage lines and 0 hits on the guest's player by a guard it owns (N1). The guest's `lifehit` on the replica was still blocked (36 -> 36), so the hit became a plain damage request with no hand-over. The guest's player took 2 hits in the window from bodies outside the shared table (local, unpaired). So the owned guards' native attacks in arm 1 (runs 4, 5) come from the hand-over. |
| 6 | 14:46-14:48 | FAIL (C2: 1 hit) | Seed retry (wait for the released body's path to run). `0x16`: `EnterFight` ok, **1 hit 3.7 s after the hand-over**; C1 (+0.04 s), C3, C4, C5, L pass. After the S window, in phase H, guards `0x1A` and `0x19` moved to the guest by its focus (both already fighting) and landed hits 2-4 on the guest's player (by guest-owned guards, at +1.2 s, +3.7 s and +6.0 s after their engage). |

**Where 3C stands after runs 1-6 and arm 0:**

What is shown:
- **The hand-over works:** a guard the guest provokes is the guest's within 0.04 s every time (runs 2, 4, 5, 6), and the host's copy becomes a replica 0.03 s later.
- **The fight then runs natively on the guest's machine:** fight path 163, focused on the guest's player, attacks (path 173), and hits landed by guards the guest owns (runs 4, 5, 6: 1, 2 and 4 hits).
- **With ownership off (arm 0) none of that happens.**
- No crash, and no key owned on both copies.

What is not met:
- C2 (>= 3 hits on the guest's player by the first engaged guard within 25 s) failed in every run. One guard lands about 1 hit per 25 s on the scripted guest.
- The bot-driven guest keeps leaving combat between pad bursts.

Open, the cheapest check first:
- does the host's own player, fought natively by its own guards, take more hits per guard in the same choreography (a native baseline for C2)? Run 2's phase H: the host took 7 hits from 3 attackers in about 15 s;
- does the FightManager's attack-token gate (`sub_161ED30`) treat the guest's player differently after a seeded fight? Read live: the guard record `+0x370` and the target's C17 state.
