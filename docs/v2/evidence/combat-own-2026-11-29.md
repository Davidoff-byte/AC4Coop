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

| run | time | result | notes |
|---|---|---|---|
| 7 | 15:30-15:32 | FAIL (C2: 0 by the first guard; 4 by owned guards) | **The seed now calls the FM's own fight start** (`sub_1625590(fm, guard, player)`: remove and re-add the guard's record, conflict start, status 1, cross targets). FM state is logged per second on both copies. Native baseline (the host's own guards fighting the host in phase H): each guard has a record with status 1, its target is the host player's record, the FM target is the host player, the token toggles to 1. **Guest guard `0x1C` (engaged by focus) now matches it:** status 2 -> 1, record target = the guest's player, FM target = the guest's player, token 1, fight path 163 -> attack 173 -> a hit on the guest. Hits on the guest's player by owned guards: 4 (2 before). **The provoked guard `0x16` did not:** it was hit (lifehit + pad blows) while a taken replica. After the release its path read 0/0, it got no fighter record (rec 0; the FM start created only the player's), and it never fought. Next: unstick (an engaged guard whose path stays 0 for ~45 updates after its seed is taken one update, released, reseeded; at most 2 tries) and the ground stage in the log. |
| 8 | 15:37-15:39 | FAIL (C2: 0) | Unstick added (it did not fire) and the ground stage logged. **This time the provoked guard `0x16` fought natively at first:** record with status 1, token 1, stage 4 (fight), attack path 173. About 4 s later its FM record was gone (rec 0, status 0, token 0). It stayed in fight path 163/326 -> 163/327, focused on the guest's player, for the rest of the window, with no attacks and no hits. No death was logged (its life was reported once in the window). |

**Run 7-8 findings, and the next RE target:**
1. **Missing FM coordination was the first gap.** A seeded guard fought on its own state machine with no FightManager record: no status 1, no FM target, no attack token. The FM's own fight start (`sub_1625590`) closes it; the guard then matches a native host guard (record, status 1, FM target = the guest's player, token).
2. **The guard then falls out of the FM within seconds and keeps "fighting" on its state machine alone.** Natively, the guard's own AI statechart holds it in the FM while it is in its conflict state, and the state's exit removes it (`sub_16200F0`; the event-165 / `sub_13A19B0` note in `ops/evidence/guard-ai/fightmanager.md`). Our seed (stimuli 8 + 257, the FM start, `EnterFight`) does not put that statechart into conflict, so the statechart drops the record. UNVERIFIED: the next check reads the guard's alert / detection state (`AIAlertState`: +0x40 detection bits, +0x146 alerted; `AI_Detection_GetStateName` 0x013DD550) on a seeded guard versus a native one.
3. **The rig's provoked guard is the hardest case.** It is hit while a taken replica (lifehit and pad blows), so its fight state machine starts late or reads 0/0 (runs 5, 7).

**Run 9, pre-registered before the run (oracle unchanged):** `S-combat-own.ps1 -Arm 1 -Conflict` (`Coop.OwnConflict=1`). The
seed calls the engine's own fight action recipe (`sub_1C50970`: AI event, deactivate the current logic, build the
conflict package `sub_1342F70(&guard, &player, -, 1, 0)`, install it `sub_73C380`) in place of the FM-only start
(`sub_1625590`). The per-second `[Own] fight` line adds the guard's CharacterAI logic slot 4 (`*(*(ai+0x30)+0x10)`), its
vtable and bit 4 of `*(*(ai+0x40))`. Hypothesis holds if the first engaged guard shows a CLConflict logic (alone or as a
CLReaction's child) and keeps its FM record (rec != 0) through the window; C2 decides the run.

| run | time | result | notes |
|---|---|---|---|
| 9 | 15:51-15:54 | FAIL (C2: 0) | `OwnConflict=1`, the bare conflict install. C1 (+0.04 s), C3, C4, C5, L pass. The install ran (`conflict start installed`, `EnterFight ok` at the same update), then guard `0x16` read **AI logic slot 4 empty, bit 4 clear, no FM record, path 0/0** for the whole window, standing 7.1 m from the guest's player. **Native baseline in the same run** (the host's own guards `0x17`, `0x18`, `0x1B`, `0x1C` fighting the host, 66 per-second lines): every line reads slot 4 = **CLReaction** (vt `0x026A29E0`), bit 4 set, record status 1 (status 2 once). So a native fight is carried by FightParams' reaction (`sub_1343D30` -> `sub_1342F70` -> `sub_197D230`, which wraps the conflict in a CLReaction, `sub_1322AA0` -> vt `0x026A29E0`, IDA 2026-11-29), not by a bare CLConflict. The direct install is removed. Also seen: before the seed (still a taken replica) the guard's slot 4 was already empty. |

**Run 10, pre-registered before the run (oracle unchanged):** `OwnConflict=1` now means the reaction seed. The seed's stimuli
(8, 257) wait until the released body's behaviour has run 2 updates (runs 4-9 posted them on the tick of the hand-over,
while the body was still taken, behaviour off). Then the guard gets ~60 own updates for its own reaction (slot 4 =
CLReaction with bit 4, logged `its own reaction`), else the run-8 direct entry (FM start + `EnterFight`). Hypothesis holds
if the first engaged guard logs `its own reaction` and its per-second lines then match the native baseline (CLReaction,
bit 4, status 1); C2 decides the run.

| run | time | result | notes |
|---|---|---|---|
| 10 | 16:00-16:03 | FAIL (C2: 0 by the first guard; 1 by owned guards) | Reaction seed. C1 (+0.04 s), C3, C4, C5, L pass. **The stimuli after the release do start each guard's own reaction:** `0x16` (the provoked one, logic slot empty before) read CLReaction + bit 4 0.08 s after them; `0x1C` and `0x1B` (engaged by focus, CLReaction already) the same. `0x1C` then fought natively: status 2 -> 1, record target = the guest's player, token 1, attack path 173, **1 hit** at +3.5 s. **Then the reaction drops:** `0x1C` after ~10 s and `0x1B` after ~8 s read logic none, bit 4 clear, no FM record, and stood 1 m from the guest's player in fight path 163/327 for the rest of the window without attacking (the runs 4-8 idle). `0x16` lost its reaction within 0.85 s and read path 0/0 for 20 s; no unstick fired, so its own update did not run 45 times with path 0 while latched (UNVERIFIED which: the next build counts its own updates). |

**Run 11, pre-registered before the run (oracle unchanged):** as run 10, plus a keep-alive: while the guest's player still
fights an owned seeded guard (the 12 s latch) and the guard has no reaction (slot 4 not CLReaction or bit 4 clear), the
tick posts stimuli 8 + 257 again, at most once a second (`[Own] keep`). Per-second lines add the logic slot pointer (a new
reaction instance shows as a new pointer), the guard's own-update count since the last line, and its hp/dead. Hypothesis
holds if a keep-alive brings back a reaction (new slot pointer, bit 4, status 1) and the guard attacks again; C2 decides.

| run | time | result | notes |
|---|---|---|---|
| 11 | 16:09-16:11 | FAIL (C2: 0 by the first guard; 2 by owned guards) | Keep-alive + own-update count + hp/dead. C1 (+0.04 s), C3, C4, C5, L pass. Every guard's own update ran at ~26/s throughout. **The "lost reaction" is death:** from the line the logic empties, each guard reads hp 65535, dead 1. `0x16` died 0.8 s after its hand-over, right after the rig's pistol shot; `0x1C` fought (status 1, token, attack 173, 1 hit) and died ~6 s after its hand-over; `0x1B` fought (1 hit; hp 36 -> 34 -> 32 -> 30 -> 28 under the guest's blows) and died ~11 s after. The keep-alive fired once per guard, on the dead body. Runs 4-10's "guard waiting 1 m away in 163/323-327 without attacking" matches a dead guard's frozen path (those runs logged no hp/dead: inferred, not shown). |

**Run 12, pre-registered before the run (oracle unchanged, choreography changed):** C2 asks whether the guard the guest
provoked attacks it natively; runs 4-11's phase S (a pistol shot, then 30 attacks) killed that guard first (run 11). From
run 12, phase S is the lifehit on the replica (the engagement, as in runs 4-11) and then 27 s passive; phase H (the native
baseline) is the host's lifehit on its own soldier, then 9 s passive. Builds and flags as run 11. Arm 0 is re-run with the
new choreography after it (N1 unchanged). Risk named before the run: a passive guest may be killed (run 2's host died after
7 hits from 3 guards in ~15 s); a death reload would fail L.

| run | time | result | notes |
|---|---|---|---|
| 12 | 16:15-16:17 | FAIL (L6) - **C2 PASS** | Passive guest. **V, C1 (+0.04 s), C2, C3, C4, C5 pass.** Guard `0x16` (provoked by the lifehit while a replica) got its own reaction 0.06 s after the post-release stimuli and **hit the guest's player 7 times** (+3.3, +8.5, +10.8, +13.3, +15.5, +18.2, +22.2 s after the hand-over); all 7 hits on the guest came from guards it owns. The 7th hit killed the guest's player; its checkpoint reload (world gen 3 at 199.2 s) left the host 0 presence records for ~5 s (L6). The pre-registered L has no reload exception, so the run is a FAIL. |

**Run 13, pre-registered before the run (oracle unchanged, choreography changed):** phase S is 14 s passive after the
lifehit (run 12: 4 hits by +13.3 s, death at the 7th, +22.2 s), then the guest teleports back to its start (~68 m from the
soldiers, past the ~60 m cull), which ends the fight; then 12 s to the mark. Everything else as run 12.

| run | time | result | notes |
|---|---|---|---|
| 13 | 16:21-16:23 | **PASS** (L, V, C1-C5) | Passive 14 s, then the guest leaves. Guard `0x16` (provoked by the lifehit while a replica) was the guest's 0.04 s after the engage line; its own reaction 0.05 s after the post-release stimuli; **4 hits on the guest's player** (+4.4, +8.1, +10.5, +13.2 s after the hand-over), all by it. After the guest left (68 m) the guard went back to the host when it unloaded on the guest (role changes 2, C3); 0 keys owned on both copies (C5); S-link PASS. |

**After run 13 (before runs 14-15):** the keep-alive is removed. It never brought a reaction back: its 19 fires in runs
11-13 were on dead guards (11, 12) or on a guard 68 m away after the guest left (13), where posting the guest's sight
stimulus is wrong. Run 14 = arm 0 with the run-13 choreography (the pre-registered control, N1 unchanged); run 15 = arm 1
again on the same build (the build to commit, asi sha256 prefix `0F8BD81BD5C03DCB`).

| run | time | result | notes |
|---|---|---|---|
| 14 | 16:26-16:28 | **PASS** (arm 0 control: L, N1) | `OwnCombat=0`, run-13 choreography, the commit-candidate build (`0F8BD81B`). 0 engage lines and **0 hits on the guest's player** in phase S (arm 1 runs 12, 13: 7 and 4, all by the guard the guest owned). S-link PASS, 0 overlapping keys. |
| 15 | 16:30-16:32 | FAIL (C2: 2) | Arm 1 on the same build as run 14. V, C1 (+0.04 s), C3, C4, C5, L pass. Guard `0x16`: its own reaction 0.08 s after the post-release stimuli, FM status 1 and CLReaction + bit 4 throughout, **2 hits** (+3.6, +12.6 s); between them it spent 6 s in path 377, stage 5, 2.3 m away (377 is the parent state of RagdollGround 380 in `statechart-ground-states.tsv`: down or grabbed, UNVERIFIED which), then attacked again. The 14 s passive window cut C2's 25 s short. |

**Run 16, pre-registered before the run (oracle unchanged, choreography changed):** after the lifehit the guest stays
passive until its player has taken 4 hits (any attacker; run 12's guest died at the 7th) or 24 s have passed, then goes
back to its start. The stop rule cannot pass C2 by itself (no attack = 24 s passive). Same build as runs 14-15. Arm 0 is
re-run with this choreography after it.
| 16 | 16:36-16:38 | FAIL (C2: 2 by the first guard; 4 by owned guards) | Stop rule. V, C1 (+0.04 s), C3, C4, C5, L pass. Two guards went to the guest (`0x16` by its hit, `0x1B` by its focus 0.7 s later), both fought natively and split the hits 2/2; the stop rule (4 hits) ended the window at 12.9 s. |
| 17 | 16:40-16:42 | **PASS** (arm 0 control: L, N1) | Run-16 choreography. The guest stayed passive the full 24.2 s (no hit ended it): 0 engage lines, **0 hits on the guest's player**. |

**Runs 18-19, pre-registered before run 18:** arm 1, same build (`0F8BD81B`). Phase S: the lifehit, then passive 25 s (the
whole C2 window, no stop rule), then the guest leaves. L gains the reload exception that `coop-model.md` 3C wrote into
this oracle before the first run (`tools/link_l6_reload.py`: a stall passes only inside a copy's left-world -> in-world
window, -15 s / +10 s; checked on run 12's logs: excused; with the reload lines removed: not excused; run 13: no stalls).
V and C1-C5 unchanged. Two runs, both reported; no further choreography change after them.

| run | time | result | notes |
|---|---|---|---|
| 18 | 16:44-16:46 | FAIL (C2: 2 by the first guard; 7 by owned guards) | Full 25 s window. V, C1 (+0.04 s), C3, C4, C5, L pass. `0x16` hit the guest twice (+0.5, +3.2 s), then spent 7 s in path 377 / stage 5 with focus none (as in run 15), then fought again without landing; guest-owned guard `0x1A` (joined by its focus on the guest) landed the other 5. |
| 19 | 16:49-16:51 | **PASS** (L, V, C1-C5) | Full 25 s window. `0x16` the guest's 0.04 s after the engage line; **7 hits on the guest's player, all by it** (+0.4 .. +23.1 s). The 7th killed the guest, which reloaded (left world 199.8 s, in world 201.8 s) with no presence stall, so S-link passed on its own. 0 keys owned on both copies. |

## Where 3C stands after runs 9-19 (build `0F8BD81B`, `OwnConflict=1`)

**The aggression question is answered.** The guest-owned guards that "landed few hits" in runs 2-8 had two causes, both
measured:
1. **Our seed's stimuli reached a body whose behaviour was still off.** They were posted on the tick of the hand-over,
   while the replica was still taken. The guard then had no reaction of its own: AI logic slot 4 was empty and there was
   no FM record. Native fighting guards always read slot 4 = CLReaction with bit 4 set and FM status 1 (run 9, 66 lines).
   - Posting the stimuli once the released body's behaviour has run 2 updates gives the guard its own native reaction
     within 0.05-0.08 s, every run (10-19).
   - The guard then fights with native FM coordination: status 1, its record targets the guest's player, tokens, attacks.
2. **The rig killed the guards it was measuring** (pistol shot + 30 pad attacks, run 11's hp/dead read). With a passive
   guest, the provoked guard hits it.

| arm 1, passive guest | 12 | 13 | 15 | 16 | 18 | 19 |
|---|---|---|---|---|---|---|
| hits on the guest by guards it owns | 7 | 4 | 2 | 4 | 7 | 7 |
| of those, by the first engaged guard (C2 >= 3) | 7 | 4 | 2 | 2 | 2 | 7 |
| verdict | FAIL (L6, before the reload exception) | **PASS** | FAIL | FAIL | FAIL | **PASS** |

**Arm 0** (ownership off, same choreography, runs 14 and 17): **0 hits** on the passive guest. Both PASS.

When C2 failed, the first guard had stepped back after 2 hits: 6-7 s in path 377 / stage 5 with focus none (runs 15,
18). In run 18 another guest-owned guard took the attacks over. This looks like native group turn-taking: UNVERIFIED, not
traced. C2 counts one guard, so it depends on how many guards join.

What is not done, and the cheapest next check for each:
- **The replica side** (S-combat v2 in `coop-model.md`: the host's replica within 3 m and its attack aliases within
  0.5 s). Not measured here; the cheapest check is the host's `[Own]` replica pose lines in these logs.
- **Kills reaching both copies.** Not measured; the guest was killed twice (runs 12, 19), and the next check is the
  host's view of that.
- **The same with host and guest swapped.**
- **`OwnCombat` and `OwnConflict` stay default 0:** 2 PASS of 6 passive arm-1 runs.

The bare conflict install (run 9) and the keep-alive (runs 11-13) are removed.

## Replica side (runs 20+), pre-registered 2026-11-29 before run 20

Build `C0D843AE` (DevTools, 383,488 B): build `0F8BD81B` plus the `[Own] track` lines (`sync/owned.cpp` Track: 20 Hz, on
the owner for 60 s after our player engages a guard, on the watcher for 60 s after it hands one away; position, the
layer-0 alias its body reads, the alias the replica drive asked for, hp, dead, host time). Same choreography as runs
18-19, arm 1, `-Conflict`. The oracle gains the two replica-side checks that `coop-model.md` 3C wrote into S-combat v2
before the first run and that runs 1-19 had no data for (header of `S-combat-own.ps1`):
- **C6:** on the host, the first engaged guard's replica is within 3 m of the guest's body of it at every paired sample
  from the hand-over to +25 s (the guest's position interpolated at the host sample's host time, samples <= 0.2 s apart),
  with >= 100 pairs. Samples from the first one either copy reads dead are cut.
- **C7:** every guest-side attack is played on the host within 0.5 s. An attack is the alias the guest's body plays at
  each C2 hit, timed from that alias's first sample; played means the host replica's body reads that alias between
  -0.1 s and +0.5 s. Needs >= 1 attack, so C7 needs C2's hits.
- Judge self-test on synthetic logs (`combat_own_judge.py`): the 0.15 s-behind replica passes C6 (max 0.32 m) and C7
  (+0.107 s); the same with the replica 4 m off fails C6 only; with the alias 0.7 s late fails C7 only.
- Runs 1-19 stand as judged (C1-C5). Runs from 20 are judged on C1-C7.

| run | time | result | notes |
|---|---|---|---|
| 20 | 19:20-19:22 | FAIL (C7: 5 of 7 attacks) | L (one stall excused by the guest's reload), V, C1 (+0.03 s), C2 (**7 hits, all by `0x16`**), C3, C4, C5 pass. **C6 PASS:** 323 pairs, p50 0.10 m, p95 0.62 m, max 0.99 m. C7: 5 attacks on the host +0.05 .. +0.08 s; 2 (both `7E73837E`) asked for by the drive at +0.12 / +0.09 s but the host body showed stand actions instead. Over the window the host body showed the asked alias in 311 of 410 samples (76 %); the rest were `069A1764` (47), `069A28A2` (42), `069A21F8` (9) in 11 episodes of 0.5-1.8 s, while its ground stage read 1 (the guest's body: 4). `069A21F8` is a stationary action in v1's player captures (`ops/evidence/kill-relay-and-combat-aliases.md`); none of the 9 aliases is in the AC4Tweaker dictionary (820,037 CRC names) or `known.py`, so names stay UNVERIFIED. |

**Run 21, pre-registered before the run (oracle unchanged, build changed):** build `FFAFE984` = `C0D843AE` plus
`[Coop] ReplicaAliasKeep` (`sync/owned.cpp` OwnUpdate: a replica body that shows another layer-0 action than the
streamed one for 2 own updates gets the streamed one again at the owner's ratio; counted in `[Stats] ownedfar
aliasKeep=`). `S-combat-own.ps1 -Arm 1 -Conflict -AliasKeep`, run-18 choreography, C1-C7 as pre-registered for run 20.

| run | time | result | notes |
|---|---|---|---|
| 21 | 19:29-19:31 | FAIL (C2: 1 by the first guard; 7 by owned guards) | **Replica side passes:** C6 312 pairs, p50 0.17 m, p95 0.47 m, max 1.00 m; C7 1 of 1 attack at +0.126 s. The host body showed the asked alias in 316 of 323 samples (98 %; run 20: 76 %). L, V, C1 (+0.02 s), C3, C4, C5 pass. Guest-owned guard `0x1B` (joined by our focus 2.2 s later) landed the other 6 hits. Its replica, as a diagnostic: 283 pairs, max 0.96 m, its 6 attacks on the host +0.05 .. +0.17 s, but asked alias shown in only 222 of 323 samples: `2E69401E` (the guest's body plays it in ground stage 1 right after the engagement and between attacks) never held on the host body (`05923BDB` stayed, 106 samples), and the keep re-played it every 2 updates (`aliasKeep` 1,921 on the guest copy, 144 on the host). Why the taken body refuses `2E69401E`: UNVERIFIED. |

**Run 22, pre-registered before the run (oracle unchanged, build changed):** build `2C616512` = `FFAFE984` with the keep
capped: a try that has not held 2 updates later is a failure, and after 3 in a row that alias is left until the stream
changes it (`[Stats] ownedfar keepGaveUp=`). Same command as run 21.

| run | time | result | notes |
|---|---|---|---|
| 22 | 19:36-19:37 | **PASS** (L, V, C1-C7) | `0x16` the guest's +0.02 s after the engage line; **6 hits, all by it**. **C6:** 322 pairs, p50 0.03 m, p95 0.59 m, max 1.00 m. **C7:** 6 of 6 attacks played on the host, +0.05 .. +0.11 s. Asked alias shown in 316 of 321 host samples. Keep: 8 tries on the host, 185 on the guest copy (27 aliases left after 3 failed tries); no crash context. 0 keys owned on both copies; at most 3 role changes per key. |

### Replica side: result (runs 20-22)

- **Position (C6) passed in all 3 runs:** the host's replica of the first engaged guard stays within 1.00 m of the
  guest's body of it (p95 0.47-0.62 m). The maximum was 0.99 / 1.00 / 1.00 m; whether something caps it at 1 m is
  UNVERIFIED.
- **Attacks (C7):** without the keep (run 20), 5 of 7 attacks showed on the host within 0.5 s. The other 2 were
  covered by local stand actions (asked alias shown in 76 % of samples). With `ReplicaAliasKeep=1` (runs 21-22):
  1 of 1 and 6 of 6 attacks within +0.05 .. +0.17 s, and 98 % of samples.
- **Gap left:** the taken body refuses some aliases, e.g. `2E69401E` (played in ground stage 1 around the
  engagement). The capped keep leaves them after 3 tries, so on the host the guard stands for those moments
  (run 21: ~5 s of `0x1B`'s 25 s). This is for 3E (visual parity).
- **S-combat-own arm 1 with the full oracle:** PASS in run 22; FAIL in run 20 (C7) and run 21 (C2, turn-taking).
  Passive arm-1 runs with `OwnConflict=1`: 3 PASS of 9 (13 and 19 on C1-C5, 22 on C1-C7).
- **`ReplicaAliasKeep` stays default 0** with `OwnCombat` and `OwnConflict`.

## Host and guest swapped (pre-registered 2026-11-29, before the first swapped run)

`S-combat-own.ps1 -Swap`, build `83C499AB` (run 22's `2C616512` plus the S-kills-own log lines, no behaviour change; `-Conflict -AliasKeep` for arm 1).
- **Phase A:** the guest goes 4 m from the soldier group while the host stays at its start (~68 m off, past the 57 m
  release distance), 30 s, so the guest claims the group. Then the host goes 6 m from it, 15 s, so its bodies load
  and pair.
- **Phase S:** the host provokes a guest-owned soldier. The lifehit must show in the host's log as "[Own] hit on
  replica" (a request to the guest); otherwise the next body, up to 3. The host is then passive for 25 s and leaves.
- **Phase H:** the guest provokes its own soldier (native baseline).
- **Oracle:** C1-C7, V, L and arm 0's N1 as in the header, with the roles exchanged. The judge reads the host's log
  where it reads the guest's.
- Runs are numbered S1, S2, ...

| run | time | result | notes |
|---|---|---|---|
| S1 | 20:48-20:49 | FAIL (C2: 0 hits; C6 max 4.17 m; C7: no attacks) | L, V, C1 (+0.02 s), C3, C4, C5 pass. **Host-side fight:** the host's own reaction followed within 0.09 s (CLReaction, bit 4), then FM status 1 and attack path 163/173 at +1 s, then path 377 / stage 5 and FM status 2 at +2 .. +6 s. At +6 s its FM record cleared and it walked off to 17 m (path 3/26), with 0 hits. **C6:** p95 0.38 m, but 4.17 m at the hand-over (+0.04 s). Before the hand-over the host's replica of `0x16` had crept +x at 0.11 m/s for 35 s (46.4 -> 50.4) while the guest's body stood at 46.7; the guard had been AI-run on the host (fighting the guest's body there) until the guest claimed it. The drive's check reads right after its own write (`stepMax` 0.01 m) and never saw the drift. The guest's replica showed the asked alias in 154 of 409 samples. Phase A also had 2 hits on the guest's player from the replica of a host-AI guard that was fighting the guest's body on the host (`Combat=0`, native). |

**Run S2, pre-registered before the run (oracle unchanged, build changed):** build `B6B59B69` = `83C499AB` plus
`[Coop] ReplicaHold`. When the scan reads a replica body more than 0.75 m off its plan, the drive does a physics write
(counted as `[Stats] ownedfar holdWrites=`). `-Swap -Arm 1 -Conflict -AliasKeep -Hold`.

| run | time | result | notes |
|---|---|---|---|
| S2 | 20:56-20:58 | **PASS** (L, V, C1-C7) | The host provoked guest-owned `0x16`: the host owned it +0.02 s after the engage line; **7 hits on the host's player, all by it**. **C6:** 421 pairs, p50 0.02 m, p95 0.41 m, max 0.85 m (S1: 4.17 m). **C7:** 7 of 7 attacks played on the guest, +0.025 .. +0.091 s. Asked alias shown in 407 of 422 samples. Hold: 5 physics writes on the host, 3 on the guest. Phase H (not judged): the guest found no body of its own near the target. 0 keys owned on both copies. |

**Run S3, pre-registered before the run:** the arm 0 control, `-Swap -Arm 0` (OwnCombat=0, so OwnConflict, AliasKeep
and Hold have no guard to act on in a fight), N1 on the host's log.

| run | time | result | notes |
|---|---|---|---|
| S3 | 21:01-21:03 | **PASS** (arm 0 control: L, N1) | Ownership off: 0 engage lines on the host; 0 hits on the host's player by a guard it owns (1 by a guard it does not own). |

**Run 23, pre-registered before the run (oracle unchanged):** the original direction with the hold, `-Arm 1 -Conflict
-AliasKeep -Hold` on build `B6B59B69`, as a regression check for `ReplicaHold` (run 22 passed without it).

| run | time | result | notes |
|---|---|---|---|
| 23 | 21:06-21:07 | **PASS** (L, V, C1-C7) | Original direction with the hold. `0x16` the guest's +0.02 s after the engage line; **6 hits, all by it**. **C6:** 422 pairs, p50 0.02 m, p95 0.38 m, max 0.84 m (run 22, no hold: 1.00 m). **C7:** 6 of 6 attacks played on the host, +0.023 .. +0.089 s. Asked alias shown in 418 of 422 samples. Hold: 15 physics writes on the guest copy, 0 on the host. No crash context. |

### Swapped and both directions: result (runs S1-S3, 23)

- **Host and guest swapped passes** (S2) with `ReplicaHold=1`. The host provoked a guest-owned guard: the host owned it
  in 0.02 s, the guard hit the host's player 7 times in 25 s, the guest's replica stayed within 0.85 m, and 7 of 7
  attacks showed on the guest within 0.09 s. The ownership-off control passes (S3).
- **S1 (no hold) failed.** The hand-over jumped 4.17 m: a guard that was AI-run until it became a replica drifted
  0.11 m/s while taken. Its new owner's guard disengaged after 6 s with 0 hits; one sample, and whether the drift
  caused that is UNVERIFIED.
- **The hold costs little and does not regress** the original direction: run 23 passes with max 0.84 m and 99 % alias.
- **3C combat by ownership now stands at:**

| direction | flags | runs |
|---|---|---|
| guest provokes | `OwnConflict` | PASS 13, 19 (on C1-C5) |
| guest provokes | `OwnConflict` + `AliasKeep` | PASS 22 |
| guest provokes | `OwnConflict` + `AliasKeep` + `Hold` | PASS 23 |
| host provokes | `OwnConflict` + `AliasKeep` + `Hold` | PASS S2 |
| controls, ownership off (arm 0) | — | PASS 14, 17, S3 |

  Passive arm-1 runs with `OwnConflict=1`: 5 PASS of 12 (13, 19, 22, 23, S2). The failures:
  - C2 in 5 runs (15, 16, 18, 21, S1): the first guard stepped back or left; turn-taking is UNVERIFIED;
  - C7 in run 20 (no keep);
  - C6 in S1 (no hold);
  - L in run 12 (before the reload exception).
- `OwnCombat`, `OwnConflict`, `ReplicaAliasKeep` and `ReplicaHold` stay default 0.

## Native step-back baseline (pre-registered 2026-11-29, before the first native run)

**The question:** C2 failed in 5 of 12 ownership runs. Each time, the first engaged guard landed 0-2 hits in 25 s. In
runs 15, 18 and 21 it spent seconds in path 377 / stage 5, and other guards took the attacks. Does a guard fighting on
its own machine, with no hand-over, do the same?

**Setup:** `S-combat-own.ps1 -Native -Arm 1 -Conflict -AliasKeep -Hold`, build `5A54E1E8` (`OwnRebody=0`).
- Phase A as usual: both players at the group, which the host owns.
- Phase S: the host goes 2 m from its own soldier, provokes it (lifehit 5 on its own body), stays passive 25 s, leaves.
- The guard runs on its own AI where it always has. The guest stands 6 m off, the same geometry as the ownership runs.

**Measures** (`tools/native_fight_judge.py`, the host's log in phase S): the first engaged guard; hits on the host's
player by it and by any guard within 25 s of its engage line; its seconds in path 377; its hits before the first 377
second.
- Sanity check on run 23's guest log: 6 hits by `0x16`, 7 seconds in 377 from +3 s, all before its first hit. So 377
  is not only a step-back after hits.

**Comparison** (the ownership runs, hits by the first guard within 25 s): 12: 7, 13: 4, 15: 2, 16: 2, 18: 2, 19: 7,
20: 7, 21: 1, 22: 6, 23: 6, S1: 0, S2: 7. C2's bar (>= 3) was met in 7 of 12.

**Decision rule, fixed before the runs** (4 native runs N1-N4, all reported):
- C2's bar met in <= 2 of 4 native runs: C2's failures match native behaviour, and the ownership path is not shown to
  lose attacks.
- Met in 4 of 4: the ownership path has a real deficit in sustained attacks, to be traced.
- Met in 3 of 4: inconclusive.

Either way the S-combat-own oracle stays as it is. Any change to C2 would be a separate pre-registered revision, decided
by the owner.

| run | time | result | notes |
|---|---|---|---|
| N1 | 21:46-21:48 | INVALID (no engagement) | S-link PASS. The host's lifehit landed on its own soldier (life 36 -> 31), but 0 engage lines and 0 hits in 25 s. |
| N2 | 21:50-21:52 | INVALID (no engagement) | The same (36 -> 31, 0 engage lines, 0 hits). |
| N3 | 21:54-21:56 | INVALID (no engagement) | The same. |
| N4 | 21:58-22:00 | INVALID (no engagement) | The same. |

**What N1-N4 show:** a hit with no attacker does not start a fight natively (4 of 4). In the ownership runs the fight
comes from the seed's stimuli (8 + 257 from the provoker's player, R-own-5), not from the hit.

**Runs N5-N8, pre-registered before N5 (measures and decision rule unchanged, provocation changed):** after the lifehit,
the host posts stimuli 8 and 257 from its player to the same body (`pilot.py stim`). That is the ownership seed's
provocation, with no hand-over.

| run | time | first guard: hits in 25 s | by any guard | first guard's seconds in path 377 | C2 bar (>= 3) | notes |
|---|---|---|---|---|---|---|
| N5 | 22:04-22:05 | 0 (`0x16`) | 7 (`0x1B` 1, `0x1A` 6) | 7 (from +3 s) | no | It fought (163), went to 377 for 7 s, fought again, then walked off (path 3). S-link L6 had a presence stall on the guest; the `-Native` path skips the reload check, and the host had taken 7 hits. Not part of the measure. |
| N6 | 22:08-22:09 | 2 (`0x01000017`) | 2 | 18 (from +2 s) | no | Alternated 163 and 377 in ~6 s cycles. |
| N7 | 22:12-22:13 | 2 (`0x16`) | 7 (`0x1C` 1, `0x1B` 4) | 13 (from +4 s) | no | One hit before its first 377. Others took the attacks. |
| N8 | 22:16-22:17 | 4 (`0x01`) | 4 | 17 (from +2 s) | yes | Alternated 163 and 377. |

### Native baseline: result

- **Native guards meet C2's bar in 1 of 4 runs.** Under ownership the bar was met in 7 of 12 runs (S-combat-own runs
  12-23, S1, S2). By the pre-registered rule (<= 2 of 4), **C2's failures match native behaviour**, and the ownership
  path is not shown to lose attacks.
- **Path 377 / stage 5 is part of a native fight cycle, not a step-back our hand-over causes.** Every native first guard
  alternated attack path 163 with 6-7 s spells of 377: 7-18 of 25 s. Other guards took the attacks in 2 of 4 runs, as in
  ownership runs 16, 18 and 21.
- **The provocation matters.** A hit with no attacker starts no fight natively (N1-N4, 0 of 4). The seed's stimuli
  8 + 257 do (N5-N8, 4 of 4).
- **What this does not settle:** whether C2 (">= 3 hits by the first guard") is the right bar for "a native fight". The
  S-combat-own oracle is unchanged. A revised C2 (for example, hits by any guard the provoker owns, measured against
  this baseline) would be a separate pre-registered change, for the owner to decide.

## Revised C2, C6, C7 (pre-registered 2026-11-29, before runs 24 and S4)

**Decided by the owner** after the native baseline. Runs 1-23 and S1-S3 stand as judged.

**Why:** native guards, with the same provocation and no hand-over, met C2 (">= 3 hits by the first guard in 25 s")
in 1 of 4 runs. First-guard hits were 0, 2, 2, 4; hits by any guard 7, 2, 7, 4. C2 measured the AI's turn-taking, not
whether the hand-over leaves a working fight. C6 and C7 followed only that first guard, so they change with it.

**The revised checks** (`combat_own_judge.py`; the verdict from run 24 / S4):
- **C2R:** >= 2 hits on the provoker's player within 25 s of the first guard's hand-over, by guards the provoker owns.
  - 2 is the fewest hits by any guard in N5-N8, so this is a native fight's floor. Arm 0 gives 0.
- **C6R:** C6 for every owned guard that hit in that window, each from when the provoker owned it; >= 100 pairs in
  total.
- **C7R:** C7 for every hit by those guards, all within 0.5 s; >= 1 attack.
- V, C1, C3, C4, C5, L and arm 0's N1 are unchanged. C2, C6 and C7 are still printed as measures.

**Judge self-test** (synthetic):
- First guard 1 hit plus another guard 3 hits: passes C2R, C6R and C7R; C2 fails.
- 1 hit in all: fails C2R only.
- That second guard's attacks 0.7 s late: fails C7R only.
- Its replica 4 m off: fails C6R only.
- The run-20 self-test is unchanged.

**What C2R alone would have said on the recorded counts** (retrospective, not a verdict; C6R and C7R were not
computed for those runs):
- Owned-guard hits: 15: 2, 16: 4, 18: 7, 21: 7, so C2R would hold where C2 failed.
- S1: 0 hits, so it would still fail.

**Fresh runs:**
- **Run 24:** `-Arm 1 -Conflict -AliasKeep -Hold`.
- **S4:** the same with `-Swap`.
- Build `5A54E1E8` (`OwnRebody=0`). Both reported.

| run | time | result | notes |
|---|---|---|---|
| 24 | 22:24-22:26 | FAIL (C7R: 3 of 6 attacks) | L, V, C1 (+0.02 s), C2R (6 hits by 2 owned guards), C3, C4, C6R (420 pairs, max 0.89 m), C5 pass. Under the old checks it would pass: `0x16` 3 hits, max 0.89 m, 3 of 3 attacks within +0.07 s. The second guest-owned hitter `0x1A` (3 hits) had no body on the host. The host's engine freed it at 175.5 s, it went to the guest ("unloaded here"), and with `OwnRebody=0` the host got no body back: 0 host track samples, so its 3 attacks never showed there. That is the identity gap of `rebody-2026-11-29.md`, caught by the revised C7R. |
| S4 | 22:28-22:30 | **PASS** (L, V, C1, C2R, C3, C4, C6R, C7R, C5) | Swapped. The host owned `0x16` +0.01 s after its engage line; 2 hits, both by it (old C2: 2 < 3). C6R 419 pairs, max 0.51 m; C7R 2 of 2 attacks, +0.07 s. |

**Runs 25 and S5, pre-registered before run 25 (oracle unchanged, flag added):** the same commands plus `-Rebody`
(`Coop.OwnRebody=1`), so every fix from today is on.

| run | time | result | notes |
|---|---|---|---|
| 25 | 22:33-22:35 | **PASS** (L, V, C1, C2R, C3, C4, C6R, C7R, C5) | All five flags. `0x16` the guest's +0.02 s after its engage line; 6 hits, all by it. C6R 420 pairs, max 0.90 m; C7R 6 of 6 attacks, +0.07 .. +0.11 s. No body loss this run (`rebodyPaired` 0). |
| S5 | 22:37-22:39 | **PASS** (the same, swapped) | The host owned `0x16` +0.02 s after its engage line; 3 hits, all by it. C6R 416 pairs, max 0.54 m; C7R 3 of 3, +0.04 .. +0.07 s. The host rebodied 4 guards when it came back from the portal in phase A (`rebodyPaired` 4). No crash on any copy. |

### With the revised checks (runs 24, 25, S4, S5)

| run | direction | flags | verdict |
|---|---|---|---|
| 24 | guest provokes | `OwnConflict`, `ReplicaAliasKeep`, `ReplicaHold` | FAIL: C7R, a hitter with no host body (`OwnRebody` off) |
| S4 | host provokes | the same | PASS |
| 25 | guest provokes | the same + `OwnRebody` | PASS |
| S5 | host provokes | the same + `OwnRebody` | PASS |

- **With every fix on, both directions pass, 2 of 2.**
- The one failure under the revised checks is a real sync gap that the old C2 could not see: a guard attacking one
  player while the other player's copy had no body for it. `OwnRebody` fixes it.
- `OwnCombat`, `OwnConflict`, `ReplicaAliasKeep`, `ReplicaHold` and `OwnRebody` stay default 0. Turning them on in the
  shipped ini is the owner's call.
- **Later the same day the owner turned them on:** default 1 in `v2/core/config.cpp` and `v2/AC4Coop.ini`
  (`tools/v2_ini_check.py` PASS). They act only with `Guards=2`; the owner then turned that stack on too
  (`shipped-2026-11-29.md`, S-shipped PASS). Every feature scenario keeps its recorded runs' values through
  `tools/scenarios/old_defaults.ps1`.
