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

## Own-saves plan (the owner, 2026-12-10: "okay, perfect, prepare for that")
Rule: **your progress is yours.** What belongs to one save (captures, chests, collectibles, unlocks) stays on that save;
what happens in a shared moment (a fight, a sink, the wanted level, weather, time) stays shared.
One player-facing switch, `[Coop] OwnSaves` (default 0 until the S2 soak passes), turns the mode on: SaveFollow off and
the per-item behaviour below. Each item also keeps its own test so a failure points at one item.

| # | item | change under OwnSaves=1 | static first (IDA) | oracle (pre-registered) |
|---|---|---|---|---|
| O1 | fort captures | FortCapture not sent or applied | none (a send/apply switch) | unit: no kFortCapture sent or applied with OwnSaves=1; live in O-soak: a fort friendly on A and hostile on B stays hostile on B |
| O2 | chests, collectibles | SharedCollect not sent or applied | none | unit as O1; live: a chest opened on A stays closed on B |
| O3 | fast travel together | refuse a locked entry on the receiver; tell both players | Travel 0x01A91BC0 on a locked entry (+0x1C): unlocks? saves? | live: A travels to a point locked on B: B logs `refused (locked)` and stays; control: an unlocked point is followed |
| O4 | fort tower hits | skip a fort that is friendly (or a tower destroyed) on the receiver | 0x017FA3D0 on a friendly fort's tower | live: A shoots a fort friendly on B: 0 DamageTower posts on B; control: a hostile fort takes the hits |
| O5 | go to partner | refuse into a restricted area | how the engine marks a restricted area from save state | live: refused with a message; control: an open area works |
| O6 | guest's own naval spawns | exempt mission / scripted ship spawns from the decline | the owner vt of mission ship spawns (0x02708E80 or other) | S-sea-defaults still PASS; S4 mission run: the guest's mission ships appear |
| O7 | guard pairing | pair only on an exact spawn key; no class+40 m pairing, no replica for an unmatched guard (each player's own) | do spawn keys / spawner specs depend on story state; mission NPC roles | S-shipped and S-kills-own still PASS on one save; O-soak on two saves: own_overlap.py 0, 0 crash contexts |

O-soak (the S2 gate): S-sea-defaults + S-shipped with `-GuestSaveFrom` a diverged save. A diverged pair is needed: save B =
save A plus a fort captured, a chest opened and a fast-travel point unlocked (to be made by the rig from the Havana
checkpoint; `rig-20261207-0030` differs from it but its story point is unknown). PASS iff every judged check of both
scenarios passes, 0 crash contexts, and O1-O4's live checks hold. Then OwnSaves default 1 and SaveFollow default 0.

Also: a guest that played with SaveFollow=1 has the host's save in its slot; OwnSaves does not restore it. The launcher
could offer the oldest AC4Coop_save_backup file back (which slot file a key maps to: UNVERIFIED).
Order: O1, O2 (switches) -> O3, O4 (IDA then code) -> diverged saves -> O-soak -> O7, O6 (RE heavy) -> O5.

## Static answers (IDA, AC4BFSP.exe 1.08, session 2026-12-10; MP binary not checked: these are SP-only paths)
- **O3 VERIFIED (decompile).** Travel `sub_1A91BC0` reads only the entry's +0x0C (world handle) and +0x14 (ref handle);
  it never reads or writes the +0x1C byte. Its 3 callers (xrefs): `sub_14BAF40` (name lookup `sub_98FC60` ->
  `sub_1A98A10`) travels only if `*(u8*)(entry+0x1C) == 0`; `sub_1A989C0` and `sub_1AAAD80` (handle callers) have no
  lock check. The +0x1C setter `sub_1ABED30` writes the byte and posts a change event (`sub_649FE0`); its 4 call sites
  are 0x01AC5264 (no function), `sub_1AC52A0`, `sub_1AC52E0`, `sub_1AC5300`. So a forced follow to a locked entry
  teleports without unlocking it. Writer families: only the setter's `mov [this+0x1C]` was read; an exhaustive writer
  sweep of +0x1C was not done (UNPROVEN that nothing else writes it). The O3 change copies `sub_14BAF40`'s rule.
- **O4 VERIFIED (decompile).** The DamageTower handler `sub_17FA3D0` (event kind 3) has no friendly-fort test. Its one
  damage veto `sub_17F9700(attacker, ammo)` is a repeat-hit test (attacker == tower +456 handle and ammo == +460). A
  posted DamageTower damages a friendly fort's tower. The O4 change skips a fort for which the engine's captured test
  `sub_1B84CC0` (forts.md s6, VERIFIED there) is true on the receiver. Whether the native projectile path filters a
  friendly fort before posting: not read (not needed for the change).
- **O6 PARTLY ANSWERED (decompile + xrefs).** The vt 0x02708E80 is referenced by 2 sites only: the per-World naval
  manager's constructor `sub_1977A60` (it is the owner interface at mgr+8, polish-2026-12-07.md) and `sub_1978FD0`. The
  manager's spawner `sub_1978B50` (1 caller: the manager update `sub_19792A0`) picks ambient candidates with
  `sub_1978790(pos, time)` and submits each through `dword_2AC1E88` vt+132 then `sub_79B8D0`. So the guest's decline
  covers the World's timed ambient batches. UNPROVEN: that no mission/scripted ship is submitted with a naval-manager
  owner (method: owner-vt xrefs + the manager's one spawner; not covered: code that adds to the manager's lists, the
  MP binary). S4's live run decides it: the guest's mission ships must appear.
