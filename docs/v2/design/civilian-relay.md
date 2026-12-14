# Civilian and animal relay ([Coop] CivilianRelay / AnimalRelay)

## Status / resume here (2026-12-13, paused)

krys paused co-op fixes until the engine SDK is fully built. Branch `feature/civ-animal-sync` (fork), worktree `D:\AC4-CIVSYNC`, clean and pushed.

**Live-verified** (the integrator's report; I did not read those logs myself): S-civ arm 0, arm 1 and arm 1 `-Animals` PASS on `43c5cad`. That build has:
- CivilianRelay, AnimalRelay and AnimalBind;
- the hiding fix;
- 400 m tiers, CivMax 96.

**Built and unit-tested, not live-tested** (all default 0):
- `CivLoadRadiusM` / `CivLoadKeepM` (`9623a6c`): crowd radius getters `0x01C0DD50/90` and `0x01C0DD10`. See "Load radius".
- `CivKeepPaired` (`f1c848f`): AI vt[15] keep redirect, plus the `0x0195F160` despawn observer. See addendum 6.

**Queued live steps:**
1. Load range: baseline, then 120/40, 200/60, 400/80 m on both copies. Compare `[Stats] civ2 load` and `range: farthest`, and the frame-time p95.
2. CivKeepPaired: arm A (0) against arm B (1) on the guest. Compare `[Stats] civ keep` "of paired bodies" and "noBody within 40 m", and check `restored` after walking away.

**Next steps (proposed):**
1. Act on those results. If "farthest" stays around 60 m with the hooks in place, find the world-streaming limit next.
2. If noBody within 40 m stays above about 2 with CivKeepPaired on: a private crowd owner, then open `ReplicaSpawn` to civilians behind `CivReplicaSpawn=0` (addendum 5).
3. The six despawn callers that don't consult the keep test (addendum 6).
4. Host-driven guest spawning lines up with the SDK spawner map (`docs/v2/re/spawner-system.md` on `feat/movement-sdk`).

2026-12-13, branch `feature/civ-animal-sync`. Status: **builds, unit-tested, not live-tested.** Both flags default to 0.
With both at 0 the code paths are skipped, apart from the new `civ` announce byte, which reads 0.

## A. The guard relay this extends (sync/owned.cpp, Guards=2)

- **Scan** (20 Hz, `engine::npc::Scan`). Fighter roles {1,3,5,6,15,16,17,23,25,28} of `entity+0x9C` (role = `>>3 & 0x3F`; names from `sub_1406C70`).
- **Announce** (`kGuardSpawned`): arch u16, pos, spawn key u64, kind, ftype, hire byte, and now the civ byte (offset 26).
- **Pair** (250 ms). Pass 1 matches by spawn key. Pass 2 matches by class tag plus position (40 m). Then merge, allocation after a grace, and a replica spawn through spawnlib when no body pairs.
- **Stream**: `kGuard` records, 43 B payload plus an 8 B record header (codec.cpp:42; the mask field is u16).
- **Drive**: replicas are taken (behaviour off) and driven inside the body's own update, from the Human update hook at 0x016FAACD.
- **Damage**: LifeFilter turns a hit on a replica into a damage request to the owner.
- **Ownership** (sync/owners.h): KeepOwner, HoldEngaged, claim and release distances. HiredSync (roles 4/5) was the template for this lane.

## B. IDA survey (AC4BFSP.exe; my copy `D:\AC4-RE\ida-civ`)

- **CrowdHerder** (owner vt 0x02708E80) spawns both the land crowd and sea traffic. `sub_1978B50` submits through `sub_79B8D0`; the per-spawn spec comes from `sub_1978790` with `req+0x31 = 1`, so the request owns the spec and frees it. Counters: herder+0x124 (land), +0x128 (naval).
- **Existing finding, not new code**: the guest declines every CrowdHerder spawn while a peer is live in world (ships.cpp g_declineOn, spawnkey DetSubmit, DeclineShipsOnly=0 by default). So today's guest most likely has no herder land crowd at all (UNVERIFIED live). With CivilianRelay=1 and Guards=2, DetSubmit now lets land specs through (`!ShipSpec`), as DeclineShipsOnly=1 does, so the guest has bodies to pair.
- **Civilian roles relayed**: 2 Civilian, 7-9 CityEvent*, 10 Orator, 12 Nurse, 14, 18 Lite, 22 Drunk, 26 Dealer, 27 Newspaper Boy. Excluded: 4/5 (HiredSync), 11/24 (horses), 19 (animals, a separate lane).
- **Animals** carry BhvAnimal (vt 0x02687168, size 0x110), not BhvGenericNPC (vt 0x026E34D8). Both object inits (0x00FC94C0, 0x016A1620) call the same base init `sub_49CF90`.
- **AnimalActor** (vt 0x0272CAF0, size 0x410) has a sub-vtable at +0x10C, as Human does. The Human update `sub_16FA7D0` has one data xref (0x026EBBE8), so the guard drive hook never runs for animals.
- **Animal update**: AnimalActor slot 14 (0x0272CB28) holds `sub_1C9B7D0`. It and the Human update are the only two code callers of the base `sub_52DF80`, so `sub_1C9B7D0` is AnimalActor's update. AnimalRelay swaps that pointer slot for a thunk that runs the same own-update handlers and then the original.
- **Safety of the shared calls**: is-alive 0x0133F550 and `Human::GetActionComponent` 0x005FC110 do only generic component lookups with null checks. GetHuman 0x013905A0 = GetEntityAI -> `sub_7026E0` -> vt[18](0) - 0x10C.
- **R6 caution**: removing a civilian runs the PickpocketBump statechart teardown (crash family at 0x009F9444, docs/v2/re/r6-statechart.md). This lane therefore **never removes a guest civilian**: surplus bodies are hidden (Entity::SetIsHidden with the SafeHide checks) and shown again later.
- **Animal spawn/unspawn notification** (2026-12-13, AC4BFSP, read in IDA):
  - AnimalAI (vt 0x026DC598) slot 8 (0x026DC5B8) = `sub_1650D50`. When entity+0x9C reads kind 2 and role 19, it builds an AnimalSpawnedEvent (vt 0x0270614C, size 0x30; the event's own placement ctor is 0x0192A680) and fills it:
    - event+0x20 = the entity handle (entity+0xC8);
    - event+0x10 = the entity position.

    It posts the event to the event manager at `dword_4DEEDD0+196` through `sub_649F80`. The allocation goes through `sub_164F8B0` (a list at 0x02AC1FBC).
  - Slot 9 (0x026DC5BC) = `sub_1650E30` raises AnimalUnspawnedEvent (vt 0x026D2FE8, size 0x10).
  - So every animal entering or leaving the world passes through these two slots. They are the place for a per-animal announce hook, if pairing on the guest by role and distance proves too loose.
  - The code that builds the animal entity itself is still not located. The AnimalActor ctor 0x01C79050 has one caller, `sub_1C835E0` (size 0x21), the class factory's create stub, so animals are built from data (a template), not by a dedicated spawner.
- **Animal health**: CSrvNPCHealth (vt 0x02712F60) derives from CSrvHealth (vt 0x02727088). The proof: the CSrvNPCHealth dtor 0x01A033B0 ends in `sub_1BFF510`, which writes the base vtable. CSrvHealth also has its own create stub (0x01C08E30), so an entity can carry a plain CSrvHealth.
  - Which class an animal carries is set in data, so static reading cannot settle it.
  - `npc::Scan` now logs, once each for the first 6 animals without a CSrvNPCHealth, their AI's service vtables, and flags a plain CSrvHealth: `[Civ] animal ... plain CSrvHealth N`.
  - Health reads for animals are only widened after that log is seen.
- **Not found**: the animal spawn function (HuntingManager vt 0x026AF530 and AnimalAI vt 0x026DC598 are leads only). METHOD: vtable xrefs from BhvAnimal/AnimalActor ctors in AC4BFSP only. COVERED: the two object inits and their callers one level up. NAMES: none. -> UNPROVEN; AC4BFMP not checked.

## C. Design

- **Pair and drive, don't spawn.** The guest's own crowd bodies are paired to host NetIds. No civilian replica is built: herder specs are request-owned and transient, and a declined spec never learns its class, so there is no archetype to rebuild from.
  - Pairing (`civ::PairTier`): tier 2 for the same class tag within 40 m; tier 4 for any body of the same lane after 3 s (`kCivAnyUs`). Guard NetIds never take a civilian body, and the other way round.
- **Host owns for good.** Only the host (`g_self==0`) allocates civilian NetIds, and only for bodies within CivRadiusM (40) of a remote player, at most CivMax (32). KeepOwner holds them; there is no hand-over.
  - The host removes a NetId past CivRadiusM+10 from every remote player (hysteresis, `civ::HostKeeps`). When a NetId drops on the guest, its body is released to its own AI first (dropAtUs path).
- **Hiding surplus.** The guest hides its loose relayed bodies (no NetId after 3 s) inside CivRadiusM of the host's player. It shows them again past +15 m, when the lane is off, when the link is down, and on a world reload.
- **Rate**: civilians stream at 10 Hz (guards 20 Hz). 32 x 51 B x 10 = 16 KB/s at the cap.
- **Two scans**: fighters first, then a civilian/animal pass that appends, so civilians can never crowd guards out of the 192-row scan.
- **Animals**: the same lane, keyed by role 19. BhvAnimal is accepted as the behaviour component, health is optional, and the drive comes through the AnimalActor update thunk.

## D. Flags (v2/AC4Coop.ini, [Coop] unless noted)

| key | default | meaning |
|---|---|---|
| CivilianRelay | 0 | the civilian lane (needs Guards=2) |
| AnimalRelay | 0 | the animal lane (needs Guards=2; installs the AnimalActor update thunk) |
| CivRadiusM | 40 | the shared area |
| CivMax | 32 | most civilian/animal NetIds at once |
| CivHideSurplus | 1 | hide the guest's spare civilians in the shared area |
| [Log] CivCensus | 0 | the 5 Hz [CivC] census for the judge |

Logs:
- `[Civ] ... paired` and `[Civ] ours ...` (both capped at 400 lines).
- `[Stats] civ ours= theirs= (animals) driven= noBody= hidden= alloc= far= pairSame= pairAny= tx= held= hides= shows= hideFail= ~B/s` every 5 s.

## s6. Oracle (pre-registered 2026-12-13, before any run)

`tools/scenarios/S-civ.ps1` runs S-link from the Havana boot save. `tools/civ_judge.py` reads the [CivC] census:
- **V**: host `ours` max >= 5, else INVALID.
- **P1**: coverage >= 0.90.
- **P2**: replica position vs the owner at t - 150 ms, p95 <= 0.5 m.
- **X**: guest loose visible civilians within 30 m of the host, median 0 and p95 <= 2.
- **D**: no replica alive more than 1.5 s after the host's death.
- **C**: 0 crash contexts.
- **L**: S-link PASS.

Arm 0 (CivHideSurplus=0) must read CONTROL OK (X False). `civ_judge.py --selftest` runs the judge on synthetic logs: one passing set, then each check broken in turn. Result: SELFTEST PASS.

### Results and amendment 1 (2026-12-13)

Integrator, build c7a162e (contains 77fd097):
- Arm 1 PASS and arm 1 -Animals PASS (host 11 civilians, P1 coverage 1.0, P2 p95 0.008 m, X extras 0).
- Arm 0 read CONTROL BLIND: X was True with hiding off.

Reading: coverage 1.0 at 11 NetIds means every guest crowd body near the host carried a NetId, so there was no surplus for X to see.

Amendment 1 (registered before its first run):
- Both arms run with `Coop.CivMax=6`, below the crowd at the spawn.
- Arm 1 adds check **H**: the median of the guest's hidden count after warm-up is >= 1, so X cannot pass on an empty area.
- Thresholds are unchanged.
- If arm 0 is still blind at CivMax=6, CivHideSurplus stays unproven at this spot. The next rig would be a denser spot (market) chosen before the run.

### Results and amendment 2 (2026-12-13)

Integrator run civhide-arm2 (build 0ecd7e0, `-Animals`, arm 1 at CivMax=6). Its logs: `local/live-2026-12-13/civhide-arm2`, host 15868, guest 15656.
- Both copies logged `(animals 0)` in every `[Stats] civ` line and no `[Civ] animal` line.
- AnimalRelay=1 was set, and the AnimalActor update slot was installed.
- These logs cannot tell "no animal within 55 m of a player" from "the scan drops animals". Nothing recorded entities that were dropped.
- The civilian checks are fine on the same logs:
  - `civ_judge.py` (amendment 1) gives PASS: P1 5832/5832, P2 p95 0.012 m, X median 0, H hidden median 4.
  - So CivHideSurplus acted at CivMax=6. Arm 0 still has to read CONTROL OK.

Amendment 2 (registered before its first run):
- **Diagnostics** (read-only, with AnimalRelay): every 5 s, `[Stats] animal world role19=N nearest=D m at X Y Z updates=U scan inRange= comps= skel= bhv= ai= named= bhvAnimalOtherRole=`.
  - `role19` counts every world entity with +0x9C role 19, with no range limit.
  - `updates` counts AnimalActor update calls.
  - The scan fields are cumulative counts of how far in-range role-19 bodies get through `npc::Scan`.
  - So the next run names the cause:
    - `role19=0`: no animal loaded.
    - `inRange=0`: animals exist, but none are near.
    - `inRange>0, named=0`: a filter bug, and the stage where the count stops names the filter.
- **Rig**: `tools/scenarios/animal_rig.ps1` teleports both players beside the nearest role-19 entity from the host's line. It does not when z < 1.0 (sea); "NONE" then means INVALID.
- **Judge**: `civ_judge.py --animals` swaps V for **VA**: the host named >= 2 animals, else INVALID. H is not applied in this mode.

### Results and amendment 3 (2026-12-13)

Integrator run civ-animals2 (build 44258b1, `-Animals`, arm 1). Logs: `local/live-2026-12-13/civ-animals2`, host 9460, guest 22040.
- animal_rig teleported both players beside the one role-19 entity in the host's world, at (47.5, -69.9, 3.7).
- Host: `role19=1 inRange=4039 ... named=4039`.
- Host named it `00000024` (role 19, class 01A4).
- The guest paired it: same class, 0.0 m.
- But all 1110 guest census samples read `taken 0`. The guest's `driven=5` of 6.
- The animal never moved; its owner path was 0.0 m.
- No `[Civ] animal` service line appeared, and that line fires for any named animal without CSrvNPCHealth. So this animal has **CSrvNPCHealth**, and hits on it take the normal LifeFilter path.

Cause, partly by reading the code; the live part is UNVERIFIED:
- `taken` is only set inside OwnUpdate.
- OwnUpdate only runs for an entry whose `e.human` equals the pointer the update passes. For an animal that pointer is the AnimalActor (ecx of slot 14, vt at +0).
- `e.human` is `npc::HumanOf` = GetHuman 0x013905A0. Its chain: AI+0x20, IsKindOf AbstractEntityAI (0x006FCC10, class from 0x007CC350), +0x84, +0x24, vt[18](0) - 0x10C.
- The run shows that chain does not give the AnimalActor, or gives null.

Fix:
- `AnimalBind` runs first in every AnimalActor update (`tick::SetAnimalPre`).
- It reads two candidate entities from the actor, both guarded:
  - `*(actor+4)`, the Human convention (Human::GetActionComponent 0x005FC110);
  - `*(*(actor+0x108)+4)`, the read the AnimalActor update `sub_1C9B7D0` uses itself.
- When a candidate equals a paired replica animal's body, the actor is bound to that entry, with one `[Civ] animal <id> actor <p> bound to body <p> via ...; GetHuman gave <p>` line.
- Host-owned entries are never bound.
- The census id line now ends `upd N hum 0|1`: own-update calls, and whether `e.human` is set.

Judge (amendment 3):
- With `--animals`, VA is >= 1 animal NetId, and P1 and P2 count animal NetIds only.
- Justification: the checks are per NetId, and one animal sampled at 5 Hz gives > 1000 samples. Telling several animals of one class apart stays untested.
- An `animal <id>: owner path` line marks a static animal (P2 cannot see a drive error on it).
- On civ-animals2 the amended judge reads **FAIL** (P1 0/967, animal never taken), which is the true result.

### krys live session and amendment 4 (2026-12-13)

DevTools build e9ae797b, host 22468, guest 28440 (logs: `phase1_log_<pid>.txt` in the game folder). krys reported that civilians "just disappear" on the guest.
- Host at 229 s: `ours=32 alloc=42 far=10 held=305 ~16320 B/s`. The host was at CivMax.
- Guest at 246 s: `theirs=32 driven=32 hidden=35 hides=68 shows=19`. The guest paired 45 bodies, distance p50 0.0 m, p90 1.9 m, max 13.7 m.

Cause:
- The guest's crowd is the host's crowd: same class at 0.0 m.
- So its unpaired bodies near the host were the host's **unnamed** civilians (unnamed because of the cap), not extras.
- CivHideSurplus hid them in plain view.

Changes:
- **Hiding**: CivHideSurplus defaults to 0. When it is 1, the guest:
  - never hides while it holds CivMax host NetIds;
  - never hides within 25 m of its own player, and shows a hidden body again under 20 m;
  - hides only within 40 m of the host's player (`kHideAroundHostM`, inside the ~60 m load radius), not CivRadiusM;
  - hides at most 2 bodies per 250 ms.
  - The reasons it did not hide are counted: `noHideCap`, `noHideNearMe`, `showNearMe`.
- **400 m** (krys):
  - CivRadiusM 40 -> 400, CivMax 32 -> 96, the entry table 192 -> 320.
  - Stream tiers by distance to the nearest remote player: 10 Hz under 40 m, 2.5 Hz under 150 m, 1 Hz beyond, phased by NetId.
  - The last quarter of CivMax is kept for bodies within 40 m.
  - At most 16 new civilian NetIds per 250 ms pass, because the reliable window holds 256 events.
  - Far records keep the full 51 B record; no compact far packet was written.
- **Real reach**: the relay reaches only where both copies have bodies loaded.
  - The project's measured land load radius is ~60 m around each player (npc-spawning.md F3, S-handover run 3).
  - No static constant has been found (N4, UNPROVEN).
  - So with both players together, the effective range is about 60 m, whatever CivRadiusM says. With the players apart, it is the overlap of their two load areas.
  - `[Stats] civ2 ... range: N bodies loaded, farthest D m` logs it live on each copy.
- **Bandwidth**: logged as `[Stats] civ2 sent B/s near/mid/far`.
  - Estimate at CivMax 96: 40 under 40 m x 51 B x 10 Hz = 20.4 KB/s, plus 56 at 40-150 m x 2.5 Hz = 7.1 KB/s, about 28 KB/s.
  - Worst case, all 96 under 40 m: 49 KB/s.
  - Inside ~60 m of load radius, the mid and far tiers will rarely have members.
- **Oracle**: X and H become info only. The verdict is V (VA) P1 P2 D, and S-civ runs at the shipped CivMax 96 and CivRadiusM 400.

### Load radius: CivLoadRadiusM / CivLoadKeepM (2026-12-13, krys: "change the game's loading")

IDA, AC4BFSP only (AC4BFMP not checked; the mod runs on SP):

| VA | What | Value |
|---|---|---|
| `0x01C0DD10` | inner keep radius getter | S+0x40, **15.0** without S |
| `0x01C0DD50` | outer radius getter | S+0x44, **60.0** without S |
| `0x01C0DD90` | outer radius, capped by a zone override | (`sub_70E970` -> `sub_6E32A0`, +0x184 when the flag at +0x18C is set) |

- S is `*(*(this+4)+0x904)`, cached at this+0x11C. `this` is the population object at CrowdHerder+0x68.
- `0x019644E0` is the per-member despawn test:
  - inside the inner radius it keeps the member;
  - between inner and outer it keeps the member only while `sub_639650(pos, 3)` (on screen) says so;
  - past the outer radius the member despawns.
- `CrowdHerder::UpdateStep1` `0x019792A0` reads both outer values: DD50 at `0x0197946F` and DD90 at `0x0197947A`. Members flagged 0x1000000 at +0x50 use the zone value.
- Other callers: DD50 `0x0198F16E` and `0x0199D50C`; DD90 `0x0198F178`, `0x0199D516`, `0x01C15C8F` (`sub_1C15C00`, a radial table over the radius) and `0x01C4BE1D` (`sub_1C4BDC0`, member collection).
- This is the measured "~60 m load radius" (npc-spawning.md F3, N4). The value is data (S+0x44); 60.0 is only the fallback without S.
- The member **count** is a separate cap: `sub_19792A0` reads `*(*(herder+0xA4)+0x924)+0x1C` (`0x019793C9` / `0x01979403`). It is not raised here, so a larger radius spreads the same count wider.

Flags:
- `CivLoadRadiusM=0` (vanilla) hooks DD50 and DD90 (expected bytes `83 B9 1C 01 00 00 00` / `55 8B EC 51 83 B9 1C 01 00 00 00`) and returns max(original, N).
- A zone override below the vanilla value is kept (DD90 compares against DD50's own value).
- `CivLoadKeepM=0` hooks DD10 the same way: members inside it are never despawned, on screen or not.
- Each copy applies its own value. `[Stats] civ2 load: outer O -> N m keep I -> K m (getter calls) frame ms p50 / p95` shows the radii and frame cost. `[Stats] civ2 ... range: farthest D m` shows the effect.

Risks (UNVERIFIED live):
- Frame time.
- Members spawned or kept where the world cells or navmesh are not streamed (spawn points come from loaded data, so the world's own streaming may still bound it).
- Fewer members near the player at the same count.
- Mission zones that lower the radius keep their limit.
- No removal path changes, so the PickpocketBump removal family is not touched beyond more despawns at a larger distance.

### Addendum 5: the game's own crowd handover and spawn path (2026-12-13, design only, no runtime change)

Source: `docs/v2/re/spawner-system.md` on `feat/movement-sdk` (20b30f0), sections 5, 7 and 7b ([V] there = read in SP IDA by that thread; I re-read none of it). Our facts below cite this branch's code.

**Q1. Could the guest take matched civilians through the crowd handover (CrowdAcquisition) instead of the OwnUpdate takeover?**

What the handover is:
- `sub_12AD3E0` (the CrowdAcquisition client, strategy 5) finds a live crowd member with `sub_196E380`.
- `sub_194EA20(herderReq)` then ends the herder's request with **mode 1**, so the body stays, and zeroes two AI fields (+0xE8 -> +0x54 / +0x5C).
- It then stores the pair (new request, body) at client+0x70.
- Only mode 4 removes a body (`sub_5BF290` branches on req+0x2C).

What it would fix:
- Our replica today is still a herder member on the guest. The guest's herder can despawn it under its own rules: age > 1000*cfg+0x48, the density grid, or past the outer radius when off screen (`sub_19644E0`).
- Each such despawn loses the pairing and re-pairs. The `[Stats] civ` noBody count and the re-pair churn are the symptom.
- Once handed over, a body is out of every herder rule.

Why not now (risks):
1. **No removal path of our own.** After mode 1 the body has no herder request. The only safe removal is `sub_79C6C0(req, owner, 0)` + `sub_79B920(req, 4)` on a request that owns the body. `World::RemoveEntity` directly is the 3/3 crash rule.
   - So we would also have to build the second half: a request of our own, with spawnlib's `PrivateOwner`-style owner interface, paired with the body.
   - Pairing a body with a request is what CrowdAcquisition does inside client+0x70, and its layout is not read. Getting it wrong leaks a body or crashes on world unload (the fast-travel-crash family).
2. **Density goes up.** `sub_1969D10` decrements the herder's land count (+0x114) when a record leaves. The herder then spawns replacements while our handed-over bodies stay, so the guest's crowd grows by the number of relayed civilians. That means memory and pool pressure (the PickpocketBump removal family).
3. **AI.** The two zeroed AI fields mean the body stops behaving as a crowd member. Fine for a replica, since OwnUpdate drives it. But a handover is one-way: the body can't go back to the herder when the host's NetId leaves, so we'd have to remove it (risk 1).
4. **Thread.** The pipeline calls are game tick only. Our scan and pair already run there, so this one is not a blocker.

Lower-risk alternative (recommended next step): keep the herder's ownership and only suppress its despawn of paired bodies. The spawner map lists three seams:
- the herder's keep list herder+0xA0;
- the AI vt[15] "keep" answer the herder already respects;
- a detour of `sub_79B920`, filtered to our bodies (npc-spawning §Suppression).

Suppression needs no new removal path: when the host's NetId goes, we drop the keep and the herder removes the body itself, with mode 4. It needs one SP read (who reads herder+0xA0 and the AI vt[15] slot) before a flag (`CivKeepPaired=0`). `CivLoadKeepM` (9623a6c) is a coarse form of the same thing: it keeps every member within N m.

**Q2. Could the host make the guest spawn a body for an unmatched civilian (the noBody case)?**

There are two engine paths:
- (a) Our own spawnlib replay: `Want(arch, key, tag)` replays a learned engine spec through `sub_569560` -> `0x0079C6C0` -> `0x0079B8D0`. Guards already use it (`[Coop] ReplicaSpawn`, owned.cpp, after a 2 s noBody within 40 m).
  - The civ lane is excluded there today by `!e.civRole`.
- (b) The map's section 5 sequence: clone a live entity's params, wrap them in a type-2 SpawningSpecification, place it, submit with our own owner.

Risks:
1. **Owner.** Crowd specs are submitted by the CrowdHerder, owner vt `0x02708E80`, the same owner object spawnlib treats as the naval owner. Path (a) keeps the real owner, so the herder would adopt a replayed civilian as a member (agent record, land count) and could despawn it again. That is UNVERIFIED either way.
   - spawnlib already needed a private owner for ships for exactly this reason (v1 AV `0x1C27B25` / `0x1425954`). Civilians would need the same before (a) is safe.
2. **Library coverage.** spawnlib learns only specs whose params are NPC / Character (`0x026FD610` / `0x026FD4F0`). Whether crowd specs pass that filter, and whether the civ `arch` we announce matches spawnlib's class key, is not checked. Path (b) needs a live body of the archetype on the guest, the same condition under which we would usually already have something to pair.
3. **Rate and memory.** Each build takes 31-32 ms (v1 T8), and spawnlib allows 1 submit per 1.5 s and 16 queued. At CivMax 96 that is far too slow to fill a dock, so this covers a few near civilians (the 40 m zone), not the crowd. Every extra body is outside the herder's count: density and pool risk as in Q1.2.
4. **Removal.** A body we built is removed through its own request with mode 4. spawnlib already has that for guards, so this is the safe half.

Verdict: no runtime change now. Neither path is a clear low-risk win.
- Q1 needs a removal path and a pairing layout that nobody has read.
- Q2 needs a private crowd owner, like the ship one.

Order I propose:
1. Get the integrator's load-range and S-civ live results (pending).
2. One SP read of the herder keep list / AI vt[15], then `CivKeepPaired=0` (suppression).
3. Measure the noBody count near the player with that on.
4. Only if it stays above about 2 within 40 m, do the private crowd owner and open the civ lane to `ReplicaSpawn` behind `CivReplicaSpawn=0`.

### Addendum 6: CivKeepPaired (2026-12-13)

IDA SP (session on my IDB copy; AC4BFMP not checked, the mod runs on SP):

- **Despawn:** `0x0195F160` (herder, record) unspawns one member with mode 4 when its request is in state 4 or 5.
  - The entity is the record's handle at +4.
  - It has 10 callers: `0x0195F400`, `0x0195F450`, `0x019644E0`, `0x01969830`, `0x019699B0`, `0x0196F200` (x2), `0x0196FDE0`, `0x01972010`, `0x01972150`.
- **Keep test:** `0x0194E9B0`(herder, record) returns true if the record's handle is in the keep list, or if the AI (`0x006F5F70`: entity+0xE8 -> +0x1C) returns true from vt[15] (+0x3C).
  - Keep list: herder+0xA0 (pointer), +0xA4 (capacity), +0xA6 (u16 count).
  - It is called by the radius test `0x019644E0` and by the relocations `0x0196EE20` and `0x019704A0`.
  - The age/density pass `0x01972150` inlines the same test at `0x01972213`-`0x01972264`.
  - A kept member is skipped, and the pass moves on to the next one, so blocking our bodies doesn't stop the crowd spawning.
- **Keep list add:** `0x01958390` (locks herder+0xB8, appends a refcounted handle). No remove was found in the herder range.
  - METHOD: byte scan for `movzx r,[r+0A6h]` (`0F B7 ?? A6 00 00 00`) and `mov [r+0A6h],r16` (`66 89 ?? A6 00 00 00`) over the whole SP image.
  - COVERED: the hits in 0x0194xxxx-0x0197xxxx: the check `0x0194E9B0`, the add `0x01958390`, the pass `0x01972150` and the destructor `0x01978FD0`.
  - NOT COVERED: `lea` + displacement-free encodings, and generic array helpers outside the range. The remove is UNPROVEN, not absent.
- **vt[15]** is `0x0169EB60` (`32 C0 C3`, xor al,al; ret, no stack args) on AbstractEntityAI `0x01E72108`, AbstractCharacterAI `0x01E69D88` and CharacterAI `0x026D3CD8`.
  - `0x0169EB60` is a shared return-false (50+ callers), so it can't be hooked globally.

Choice: per-body vtable redirect, not the keep list. The keep list has no proven remove, and its entries hold a reference that pins the body.
- For each paired replica body on the guest, its AI object's vptr is swapped (compare-and-swap) to a copy of its vtable (160 slots, one copy per original vtable) whose slot 15 returns true.
- Only when the original slot 15 is exactly `0x0169EB60`; otherwise it counts `noSeam`.
- When the pairing ends, or the body or AI changes, the vptr is swapped back (CAS, only if readable and still our copy).
- On a world load the records are dropped, because the bodies are gone.
- Observer: a function hook on `0x0195F160` (prologue `55 8B EC 51 53 8B 5D 08`) counts every crowd despawn, and those that hit a paired body. It is on whenever CivilianRelay or AnimalRelay is on, so the count exists with `CivKeepPaired` on and off.

Not covered by the keep (these callers of `0x0195F160` don't consult the keep test): `0x0195F450` (the +0xB0 list, entity component byte +43 == 0), `0x0195F400` (an event), `0x01972010` (clear an area), `0x0196F200`, `0x01969830`, `0x019699B0`. The observer still counts them.

Risks (UNVERIFIED live):
- vt[15] may mean more than "keep" to other callers of the same AI object.
- Code that compares a vptr directly would see our copy (virtual GetClass is unaffected, since all other slots are forwarded).
- Kept bodies never age out, so the guest's crowd holds them until the host releases the NetId.

Stats line (guest, every 5 s): `[Stats] civ keep: CivKeepPaired N crowd despawns D, of paired bodies L; kept K (now k) noSeam S restored R restoreSkipped X vtCopies V; noBody within 40 m B`.

## UNVERIFIED

1. What the herder spawns on land for the guest once allowed, and whether the guest crowd is near the boot-save spawn.
2. Whether a hidden civilian's AI keeps bumping or reacting (SetIsHidden on a crowd NPC).
3. Animals:
   - that GetHuman on an animal yields its AnimalActor with +4 = entity;
   - whether animals have a health service (if not, hits on them stay local);
   - that `sub_1C9B7D0` runs every frame for every animal.
4. Mission/AssassinPair interplay with civilians that are taken: not examined.
5. The existing guard `[Stats]` counts (owner40 etc.) include civ entries when the lane is on. Guard judges should be run with the lane off until the counts are split.
6. Whether 10 Hz is smooth enough for walking civilians (P2 decides).

## Next steps

1. Live S-civ arm 1 and arm 0, then `-Animals`.
2. Replica-spawn civilians from a herder spec captured on the host, so the guest no longer depends on its own crowd.
3. Find the animal spawn source (HuntingManager) and check AC4BFMP.
4. Mission NPCs.
