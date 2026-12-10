# Pirate sandbox (direction set 2026-12-10)

The owner (2026-12-10), after "story missions are not shared" and an MMO idea: **"i like the pirate sandbox idea"**: a
shared open world for 2-4 players where each player keeps their own story. This replaces mission sync (quest step 3 in
`quest-world-status.md`) as the next feature line. Mission sync stays possible later; nothing here blocks it.
Order: the tester build ships first (release-gate.md), then these slices. Every slice ships behind a flag at 0 until
its scenario passes; each scenario's PASS/FAIL is written here before its first run.

## What the sandbox already has (on by default, STATUS.md)
Shared world: weather and time of day (host's), wanted level, forts (tower hits, capture), plunder, chests / shanties /
fragments, the host's AI ships, naval combat, boarding, PvP, guards by ownership, the partner's body, Jackdaw and gear,
HUD / map marker, go-to-partner, fast travel together. Players 3-4: built (`Players=3/4`, host relays), S-three PASS x3
(three copies) and run 2 with four copies (`npeers-2026-12-01.md`, `integration-2026-12-05.md`); default 2.

## Decisions (owner's call; recommendation first)
- **D1 own saves. DECIDED 2026-12-10, the owner: "Yes, own saves"** (reverses the 2026-12-07 rule "the guest's save
  always follows the host's"). Each player plays their own save (`SaveFollow=0`). The tester build ships as tested
  (SaveFollow=1); the default flips to 0 when S2 passes.
- **D2 shared save progress across different saves.** With own saves, a chest, fragment or fort may be in different
  states on the two saves. Recommended: a shared pick-up/capture applies on the partner's copy only where the engine's
  own state allows it (the same gate the engine uses natively); never forces story-locked content open. Each case gets
  its own static check before the flag goes on.
- **D3 a player in a mission.** Recommended: the copy in a mission tells its partners ("in mission", mission id from
  MissionObserve); partners keep free-roaming. Whether a mission's own spawns, teleports and restricted areas conflict
  with shared guards / ships is measured, not assumed (slice S4).

## Slices
| id | what | flag | oracle (pre-registered) |
|---|---|---|---|
| S1 | partner status shows "in mission" (marker + log) from MissionObserve's mission id | `PartnerMission` | scenario TBD: one copy starts a mission from the rig; PASS iff the partner logs the mission id within 2 s on >= 3/3 starts and clears it within 2 s of the end; control (flag 0): no status line |
| S2 | own saves: every shared-world feature audited against two different saves | `SaveFollow=0` | static audit first (per feature: which engine state it writes, what it does when the partner's save differs); then a soak with two different checkpoint saves: 0 crash contexts, every judged sync check of S-sea-defaults still PASS |
| S3 | four players on the sea soak | `Players=4` | S-sea-defaults with four copies (rig capacity: UNVERIFIED on this PC): 0 crash contexts, L per pair, every partner's ghost P1 >= 90 % |
| S4 | a mission running on one copy while partners roam | none (measure) | a rig run through one story mission on the host with the guest near: crash contexts, guard ownership conflicts (own_overlap.py), ghost presence; recorded, then fixed slice by slice |

## Not in scope
Persistent servers, dozens of players, shared story progress.

## S2 static audit, pass 1 (2026-12-10, the mod's own code; engine questions open)
A code read of every v2/sync module for what each does when the partner's save differs. Engine-side answers are
UNVERIFIED until checked in IDA. HIGH risks, ranked, with the change and the IDA question:
1. FortCapture re-sends old captures: the sender sends a capture when it first sees an already-friendly fort ashore within
   250 m (forts.cpp:315-341), so a fort captured in the sender's save gets captured on the receiver. Change: send only a
   capture seen this session. IDA: does sub_1B9B3E0 on a hostile manager persist to the save / unlock region, icon, port?
2. TravelFollow follows a locked fast-travel entry (travel.cpp:117-120, 143; travel-together.md:46-47). Change: refuse when
   locked (+0x1C). IDA: does Travel 0x01A91BC0 on a locked entry unlock or save it?
3. SharedCollect has no already-taken check (collect.cpp:206-244). IDA: GcLCollectableChest (vt 0x0272BF68) open trigger in
   the opened state; does it count toward the receiver's completion?
4. Guard pairing (owned.cpp:640-662, same class within 40 m) and replicas (owned.cpp:772-783) assume the same population.
   IDA: do spawn keys / spawner specs depend on story state; are mission NPCs fighter roles (npc.cpp:148)?
5. The guest declines its own naval spawns with owner vt 0x02708E80 (spawnkey.cpp:123-128, ships.cpp:876). IDA: do mission
   ship spawns use that owner?
6. Forts tower hits have no friendly/destroyed check (fort.cpp:201-207). IDA: does 0x017FA3D0 damage a friendly fort?
7. Regroup teleport has no restricted-area check (regroup.cpp:138).
LOW: SharedRewards, SharedNotoriety (the higher level wins at join), WorldTime / WorldWeather (may override a mission's),
the partner's look (built from the receiver's own progression). NONE: MissionObserve, markers, status, FX.
Found on the way (verified in code, savefollow.cpp:30-31, 100-108): with SaveFollow=1 the guest's slot holds the host's
save after its first write; the guest's own save survives only in the oldest AC4Coop_save_backup file of that slot. The
tester README warns guests to back up first. Turning SaveFollow off for an old guest does not bring its own save back.
