# Ship visual state: sails, cannon fire, damage, cripple, sinking (static RE, 2026-12-10)

Binary: AC4BFSP.exe 1.08 (imagebase 0x400000), idb `D:\AC4-RE\ida\AC4BFSP.exe.i64` (shared session, read-only: no
rename/comment/define_func). MP: `D:\AC4-RE\ida\AC4BFMP.exe.i64`. Static only, no game run. Extends
`docs/v2/design/phase4-sea.md`, `phase5-naval.md`, `evidence/aboard-2026-11-30.md`, `ops/evidence/sail-state.md`,
`sail-sync-static-2026-11-16.md`, `sail-setter-on-clone-2026-11-20.md`. Class names from `ops/evidence/class-info-map.tsv`
(vtable / class-info / id / size) and the AC4Tweaker dictionary via `ops/tools/known.py`.

## Question
For every ship on every copy (the partner's ghost Jackdaw and the host's AI ships bound/replayed on the guest with drive
off): where do sail state, cannon fire (flash/smoke/projectile/splash/impact), damage visuals (hull stages, sails, masts,
fire), cripple and sinking come from; what follows from pose or a mirrored hull value; what must be replayed, and with
which call.

## Findings

### F1. Sails: two writers, both fed every frame by the ship's own navigation
- `sub_1A64880` (thiscall `nav`, arg `WatercraftState* st`, retn 4) is the navigation's "apply state" step. `nav+0xEC` =
  GcLShip, `nav+0xF0` = ShipPhysicComponent, `nav+0xE8` = entity, its stored state at `nav+0xB0..+0xDF` (sail at `+0xC4`).
  Body (disasm 0x1A64880..0x1A6493B):
  1. `st+0x10` = speed scale (0.5 `flt_2613564`, or `sub_193D8F0(world)+0x674` when GcLShip vfunc `+0xB8` says so);
  2. `sub_1220B40(gcl, st+0x14)` = `sub_1220960(gcl, sail, 0)` (GcLShip SailState setter, `+0xCC`) at 0x1A6490F;
  3. `st+0x25` = GcLShip vfunc `+0x19C`;
  4. `ShipPhysicComponent::SetRequestedState(phys, st)` = vtable slot `+0x188` (`mov eax,[edx+188h]` 0x1A6492F, `call eax`
     0x1A64936) = `sub_1CA3BA0` (copies 0x27 bytes to `+0x300`, sail `+0x314`).
- Callers of `sub_1A64880`: 0x1A64A0B (`sub_1A64940`, statechart method stub, called from 0x1A64DCE), 0x1A64D9E (method stub
  that copies `nav+0xB0..+0xDF`), 0x1AA2997, 0x1AA2E3E, 0x1AB4216 (`sub_1AB41D0`). These are statechart method thunks
  (`[ecx+0Ch]` = owner): the AI ship's navigation statechart calls them each frame. The same path runs on a guest's bound
  hull and on the ghost (S-sea-aboard run 3: direct `+0x314` writes held on 0.2-0.4 % of next ticks), because drive-off
  only clears ShipPhysicComponent `m_DriveEntity`; the navigation keeps running.
- Writer A (physics): `+0x314` -> SailManager `+0xBC` each update (`sub_FEDC50`, `ops/evidence/sail-state.md` 4a) -> sail
  force/speed model. This is what `PeerShipSails` substitutes today (detour on slot 0x0272D500, `v2/sync/peership.cpp:247-269`).
- Writer B (GcLShip): `sub_1220960` writes `+0xCC` (0x1220A59) and posts NavalOrderEvent (pool `sub_10828B0`) type 3
  (`+0x74` old, `+0x70` new, `+0xC6` 0, `+0xC7` instant). The GcLShip handler `sub_122DF00` case 3 with `+0xC6 == 0`
  (0x122E7C4..0x122E82F) forwards it to every object in GcLShip `+0x154` (u16 count `+0x15A`) via `sub_1693000`, and in
  `+0xAC` (count `+0xB2`) via `sub_144A510`. `sub_1693000` -> `sub_16900E0(state)` (instant: `sub_167CFD0`) writes the
  object's target `+0xB8` = `sub_16642B0(state)`, skipped when GcLShip vfunc `+0x198` (crippled, idx 95) is true.
  `sub_144A510` sets a bool `+0x60` (0/1 -> 0, 2/3 -> 1). The `+0x154` objects fit WatercraftSail (vt 0x026E1118, size
  0xC0; dtor `sub_1684010` in the same band; dictionary has `RegisteredWatercraftSail`): identity UNVERIFIED.
- The "six-cue" block inside `sub_1220960` (gates `+0x398` IsPlayerShip, `+0x3AC` = reflected name
  `PlaySoundWithSailStateChangedE3`) is the player ship's sail-change sound, not the cloth: AI ships never run it.
- Consequence: on a guest's bound hull, both `+0xCC` and `+0x314` hold the guest's local AI decision, not the host's. The
  current detour fixes only writer A, and only for ghosts. Which writer the visible cloth follows (SailManager `+0xBC` or
  WatercraftSail `+0xB8`) is UNVERIFIED; replaying at `sub_1A64880` covers both.

### F2. Cannon fire: one choke point per fire kind, below every caller
- The ship statechart's fire methods are runtime ids `dword_4E21BCC` (fire by side) and `dword_4E21BD0` (fire at a target),
  allocated in `sub_18EB550` and copied into the method table by `sub_1713820`. Code dispatchers: `sub_18FC890` (BCC;
  callers 0x122E653 GcLShip order handler, 0x196252A player handler `sub_1962290`) and `sub_18FC930` (BD0; caller 0x122E614).
- Implementations, from the state method tables `off_29D9A04` / `off_29D9B70` (pairs `func, &id`, read at 0x29D9B00..):
  - `sub_1724940` (BCC): for each ShipCannonGroupLogic (vt 0x0272D128, size 0x1A0) in `owner+0xB8` (u16 count `+0xBE`)
    with group `+0x68 == side` and (`bank == 5` or `bank == group+0x6C`), only for `mode` 1 or 2:
    `sub_1C71960(group, 1.0f, 0, flag, 0, 1.0f, force, 1, 0, ++owner+0x64 /*volley id*/, 1, 1, &out)`.
  - code at 0x1747BF0 (no function defined; prologue `55 8B EC`), second BCC handler of another state: same args, fires every
    group in `this+0x10` (u16 count `+0x16`), call at 0x1747CA0.
  - `sub_1724AE0` (BD0): target handle `*a3`; returns 2 for no target or ammo 14; computes the aim side from the owner's
    matrix (`owner+0x5C` entity) to the target (`sub_11D44E0`), then per matching group
    `sub_1C71A20(group, &target, a4, a5, ammo, volleyId, a7, &out)`.
- `sub_1C71960` xrefs: 0x17249E5 and 0x1747CA0 only; `sub_1C71A20`: 0x1724C72 only (xrefs_to, code + data, none in a
  vtable). So every group volley (player, scripted, AI) passes through `sub_1724940`, 0x1747BF0 or `sub_1724AE0`.
- How orders reach them:
  - `sub_11D4A50(gcl, side, force)` (scripted / ambient / our ghost replay): NavalOrderEvent type 0, `+0x44` side, `+0x48` 2,
    `+0x8C` ammo = GcLShip vfunc `+0x7C`, `+0x54` = world data `+0x598`. Handler case 0 (0x122E442..0x122E661): stores
    `gcl+0x568 = side`; class 8 ships take another branch (post `dword_4DE1B1C`); with a target (`+0x68`) ->
    `sub_18FC930(&target, +0xC5, +0xC4, +0x8C, +0xC3, &out)`, else `sub_18FC890(side, 5, +0x48, +0xC3, +0xC2, &out)`.
  - `sub_11D4B40(&shooterHandle, &targetHandle, b5, b4, ammo, force)`: the targeted order; one caller, `sub_1461F50`
    (ActionFireShipCannon, vt 0x026C27C0), mission scripts.
  - The AI's own combat fire: no code caller of `sub_11D4A50` / `sub_11D4B40` is an AI combat loop (11 + 1 callers read).
    The ids are runtime-assigned, so the ship statechart's data graph can invoke them without a code xref. UNVERIFIED which
    route AI fire takes; the implementations above catch it either way.
- Per cannon: group volley arms per-cannon timers; the shot list update at 0x1CB5B74 (thiscall, items `+0x10`/`+0x16`)
  calls `sub_1CB4930` per shot -> `sub_1CB29B0` (fire: `sub_1548620` projectile spawn, `sub_1CB05E0` / `sub_1CB0730`,
  UNVERIFIED as muzzle FX). Muzzle flash, smoke, ball, splash and impact are all produced locally by the shooter's copy.
- Today (`v2/engine/shipfire.cpp`): the detour on `sub_18FC890` captures only our own Jackdaw's statechart, and the replay
  is `sub_11D4A50(ghostGcl, side, force)`, which re-enters `sub_18FC890(side, 5, 2, force, 0)`. It drops `bank` (always 5)
  and `mode` (always 2), and has no target path. The GcLShip order handler is class-generic, so the same call works on an
  AI hull's GcLShip (except class 8). It cannot capture AI fire that does not pass `sub_18FC890`.

### F3. Damage visuals: WatercraftDestruction stages on every WatercraftElement, two drivers
- Elements: WatercraftElement base (vt 0x026EE630, 0x34) and subclasses WatercraftSail 0x026E1118, WatercraftMast
  0x027279E8, WatercraftYard 0x027222D0, WatercraftBoostSail 0x026C3EF8, WatercraftControlPoint 0x026CE6A0 all hold the same
  vfunc `+0xB0` = `sub_17345E0` (OnHit) and `+0xB8` = `sub_1734680` (find_bytes of the pointers: 6 vtables each). Element
  `+0x18` = its destruction object.
- WatercraftDestruction: class info 0x02A5D438 (name 0x0270E500, id 0x7C9466C0, size 0x200), vtable 0x02710C9C (ctor
  `sub_19E5A30`), GetClassInfo `sub_19C5210`. Stage index `+0x4C`; setter `sub_19D4910(destr, stage)` (if changed: `+0x4C`
  = stage, then `sub_18D1010(entity, destr+0x1C0, stage)` applies the stage). Mode `+0x0C`, flag byte `+0x1F8`, hit
  counter `+0x50`, stage table `sub_19DCE40(i)` (percent thresholds, at most 10 stages).
- Driver 1, hull ratio: the hull setter `sub_1225A10` posts ship event type 6 (`+0xD8` = hull / max) to every object in
  GcLShip `+0x124` (count `+0x12A`) via `sub_19E1430` (0x1225D0E). For mode 1, 2, 4 or flag `+0x1F8`: `sub_19E12A0(ratio)`
  advances stages (ratio 1.0 -> stage 0). Event 23 sets the stage from `+0xD0`, event 5 resets to 0 (repair).
- Driver 2, per hit: element OnHit `sub_17345E0(elem, hit)` -> `sub_19F3900(destr, hit)` (mode 0, 4 or flag): counter
  `+0x50` += hit `+0x54` x per-ammo factor (attacker GcLShip vfunc `+0x74`(hit `+0x50` ammo) `+0x48`) -> `sub_19E1170`
  stages by threshold. Then it forwards the hit to the parent entity's WatercraftElement (vfunc `+0xB0`). This is separate
  from the GcLShip ShipDamageEvent handler `sub_12295A0`, which v2 detours (`engine/pvp.cpp:157`). The caller of element
  `+0xB0` (projectile impact) was not found (see Negatives).
- The engine already has a save/restore of all stages: ActionShipDamageState (vt 0x02709D98, Execute `sub_199F3B0`; mode 0
  `sub_199E100` save, 1 `sub_199E250` restore, 2 `sub_199E380` set all). The walk: `sub_5001A0(ship entity /*ecx*/, &list)`
  (the entity's child handles, recursive, `ent+0x140` / u16 `+0x146`), per child `sub_5200C0(child, 0x029E3208 /*the
  WatercraftElement class info, via sub_1711360*/)`, then `elem+0x18` destr, then `+0x4C`. Restore refuses on a count
  mismatch (0x199E2D4). Storage is world `+0x8F4` `+0x298` (array) / `+0x29E` (count) / `+0x2A0` (hull): the player ship only.
- Chain shot (hit `+0x50 == 1`) on a ship with SailManager: `sub_FC7810(SailManager, ...)` re-arms the sail-damage timer
  `+0x2A8` (gameplay slowdown; a visual reader is not known).
- Player-only: `sub_12265B0` / `sub_12267B0` (crew reactions, rumble; gated `+0x398`), `sub_1220B60` (health stage at `+0xD8`).
- Not found statically: a "fire on deck" or smoke state of its own. Leading hypothesis (UNVERIFIED): it is stage FX of
  WatercraftDestruction (the class has `DestructionTriggerFXData` arrays in the PS3 names).

### F4. Cripple and sinking: statechart, posted by the hull setter
- `sub_1225A10`: cripple when `v24` (boardable, attacker gate) and hull <= `settings+0x58` x max: hull floored at 1,
  `+0x7C0` = 1, timer `settings+0x5C`, post `0x04DEAD5C` (91 -> 95). Sink when hull <= 0: post `0x04DEADE0` (-> 94 Sinking
  -> 93 Sunk). The visuals are those statechart states (SinkingTemplate, a class with no PC class row; UNVERIFIED).
- With drive off, the hull pose comes from the host's kShip stream, which keeps a sinking ship until it leaves
  `engine::ship::List` (`v2/sync/ships.cpp:97-150`). A sinking or listing pose follows from pose if the host's motion is
  physical. The state machine (crew, flags, sails frozen: `sub_16900E0` skips crippled ships) needs the event.

### F5. Wake, bow splash and splashes
- Components: VisualBowSplashComponent (vt 0x02698180, 0x540; refs `sub_1133AE0`, `sub_1138C00`), ImpactSplashComponent
  0x026DB140, RealBlastImpactSplashComponent 0x026DB1F0, SplashTrackingSystem 0x01E77140, NavalProjectileFXSet 0x026A85F0.
  No "wake" string exists (find string "Wake": 3 hits, all NPC wake-up). The bow-splash input (physics velocity vs
  pose delta) was not read: UNVERIFIED whether a drive-off hull, moved by `SetGlobalMatrixInternal`, shows it.
- Projectile splashes and impacts come from the shooter's projectiles (F2): the guest sees them only if its copy fires.

### F6. AC4BFMP.exe: no naval subsystem (NEGATIVE, see below)

## State table

| state | owner component | field / setter | follows pose? | today on the guest (AI) / on the ghost | needs |
|---|---|---|---|---|---|
| sail level (force/speed) | ShipPhysicComponent | `+0x314` (`+0x318` steer, `+0x320` speed) via slot `+0x188` `sub_1CA3BA0`; SailManager `+0xBC` copies it | no | AI: local nav. Ghost: partner's (detour) | replay |
| sail level (GcLShip) | GcLShip | `+0xCC` via `sub_1220960`, then order 3 to `+0x154` objects -> `+0xB8` (`sub_16900E0`) | no | AI and ghost: local nav | replay |
| sail cloth visual | WatercraftSail (UNVERIFIED) / SailManager | `+0xB8` target / `+0xBC` | no | as above | replay one of the two above (which one: UNVERIFIED) |
| broadside (flash, smoke, ball, splash, impact) | ship statechart methods BCC / BD0 -> ShipCannonGroupLogic | `sub_1724940`, 0x1747BF0, `sub_1724AE0` -> `sub_1C71960` / `sub_1C71A20` | no | AI: nothing (the local AI fires on its own; ghost hits are dropped). Ghost: `sub_11D4A50` replay (bank 5, mode 2 only) | replay (event) |
| hull value | GcLShip `+0xD0` | `sub_12279B0` -> `sub_1225A10` | no | mirrored (NavalMaxMirror + setter) | done |
| hull-ratio damage stages | WatercraftDestruction `+0x4C` (mode 1/2/4/flag) | event 6 from `sub_1225A10` -> `sub_19E12A0` | no | follows the mirrored hull (setter path) | done (via setter) |
| per-hit damage stages (torn sails, broken masts/yards) | WatercraftDestruction on each element | OnHit `sub_17345E0` -> `sub_19F3900` -> `sub_19E1170` -> `sub_19D4910` | no | AI: only from the guest's own local hits. Ghost: from local hits on the ghost | replay stage per element |
| fire / smoke on deck | WatercraftDestruction stage FX (UNVERIFIED) | `sub_18D1010` | no | as per-hit stages | stage replay (UNVERIFIED that it covers it) |
| cripple | GcLShip statechart idx 95, `+0x7C0` | post `0x04DEAD5C` (from `sub_1225A10`) | pose: listing yes; state no | setter mirror (`v24` may differ per copy) | post event on host crip |
| sinking / sunk | statechart 94 / 93 | post `0x04DEADE0` (then `0x04DEAD7C`) | pose yes (host stream) | PostSink on host sinking (`ships.cpp:367`) | done |
| boarding | sub-chart 48 / 49 | `0x04DEAE0C` / `0x04DEAE04` | n/a | kBoard (phase 5b) | done |
| bow splash / wake | VisualBowSplashComponent | input UNVERIFIED | UNVERIFIED (velocity source) | unknown | probe |
| volley counter | cannon owner `+0x64` | `++` per volley | no | local | no |

## Replay recipes

R1. Sails for AI hulls and the ghost (replaces the slot-only substitution):
- Host: per streamed AI ship, read its ShipPhysicComponent `+0x314` (u32 0..3) and optionally `+0x318` / `+0x320`. The
  value is written every frame by the host's own nav, so it is current. Send it in kShip (+1 byte, like hull/crip).
- Guest: detour `sub_1A64880` (prologue `55 8B EC 56 8B F1 83 BE F0 00 00 00 00`, thiscall, one stack arg, retn 4). When
  `nav+0xF0` (phys) or `nav+0xEC` (gcl) is a registered bound hull or ghost, set `st+0x14` = the host's / partner's sail
  (and `+0x18` / `+0x20` if steer and speed are replicated) before calling the original. The GcLShip setter (writer B,
  `+0xCC` plus order 3 to the sail objects) and SetRequestedState (writer A) then both take it; no field pokes. Keep the
  `0x0272D500` slot detour as a fallback for any other SetRequestedState caller.
- Check (static oracle -> live): read back `+0x314`, `gcl+0xCC` and each `+0x154` object's `+0xB8` on the guest. All three
  must equal the host's value within one stream tick. The visual check is weakest; screenshot only as confirmation.

R2. AI broadsides on the guest:
- Host capture: detour the three implementations `sub_1724940` (`55 8B EC` ...), 0x1747BF0 and `sub_1724AE0`, all
  thiscall(method stub; `owner = *(this+0xC)`, ship entity = `owner+0x5C`). Map the entity to a NetId through `g_host`. Record:
  - BCC: side `a2`, bank `a3`, mode `a4`, force `a5`, flag `a6`;
  - BD0: the target entity (`*a3` handle -> entity -> NetId, the guest's peer id for a Jackdaw), `a4`, `a5`, ammo `a6`, `a7`.
  Send only when `out` (`*a7` / `*a8`) became 1 (a group actually fired). Skip our own Jackdaw (shipfire.cpp owns it).
- Guest replay, exact arguments: `sub_18FC890(&statechart, side, bank, mode, force, flag, &out)` (statechart =
  `*(*(ent+0xE8)+0x1C)`, ecx = pointer to that dword, as shipfire.cpp already resolves) on the bound hull. Or
  `sub_18FC930(&statechart, &targetHandle, a4, a5, ammo, a7, &out)`, where targetHandle = the guest's local entity `+0xC8`
  handle of the target: the bound hull of that NetId, the ghost of a partner's Jackdaw, or our own Jackdaw if the host
  targeted us. The guest's local AI on that hull must not fire on its own: drop its calls at the same three detours when the
  ship is a bound hull and the call is not our replay (a re-entrancy flag).
- Hits: the projectiles' ShipDamageEvents on the guest already run nothing for bound-hull victims, and the one-authority
  rule covers our Jackdaw (`engine/pvp`). Element OnHit still runs locally (F3 driver 2), so local stage changes from replayed
  balls will appear and may differ from the host. R3 overrides them.
- Ghost improvement: send bank and mode from the existing `sub_18FC890` capture (shipfire already records `kind` / `mode`)
  and replay with `sub_18FC890` directly instead of `sub_11D4A50`, which forces bank 5 / mode 2.

R3. Damage stages (sails, masts, yards, hull pieces):
- Host, 1-2 Hz and on change: for each streamed ship, walk exactly as `sub_199E100` does: `sub_5001A0` (ecx = ship entity,
  arg = `{buf, 0x8100}` list), per child `sub_5200C0(child, 0x029E3208)` -> `elem+0x18` -> `+0x4C`. Send (count, stages
  u8[count]) (-1 = no destruction object).
- Guest: the same walk on the bound hull. If the count differs, stop (the engine's restore refuses too, 0x199E2D4). Else for
  each index where the stage differs, call `sub_19D4910(destr, stage)`. The engine's own restore `sub_199E250` does
  exactly this for the player ship. The engine also lowers stages to 0 on repair (event 5); the replay must allow decreases.
- For the ghost: the same record from the partner for its own Jackdaw (its own copy is authoritative for its own hits).
- Hull-ratio stages also follow from R3, so the R3 overwrite is the single source.

R4. Cripple: the host already sends `crip`. On the guest, when the host says crippled and the local idx 95 is not set,
post `0x04DEAD5C` through `engine::naval::Post` (as PostSink), once, instead of relying on the setter's `v24` floor.

R5. Sinking: done (PostSink once, then the hull raw). Pose follows from the stream.

## Negatives (METHOD / COVERED / NAMES)

- N1, AC4BFMP.exe has no naval classes. METHOD: `find string` (substring) for "Watercraft", "Naval", "Ship", "Cannon",
  "Sail", "SailManager", "GcLShip", "ShipCannonGroupLogic", "WatercraftDestruction", "ShipPhysicComponent", "NAVAL_COLLISION",
  "WatercraftElement", "PlaySoundWithSailStateChangedE3": 0 hits each. `find_bytes` of class ids 0x6B8F24D7 SailManager,
  0x7C9466C0 WatercraftDestruction, 0xB6870264 ShipCannonGroupLogic, 0xA058F446 WatercraftSail: 0 hits. Controls: the same
  strings and ids are found in SP (SailManager 0x2686D30, NAVAL_COLLISION 0x2691E64, id bytes 1-5 hits each), and MP
  substring search works ("Human", "Animus", "Entity" hit). COVERED: the whole MP image (strings cache 80,077; byte
  search). NAMES: class names above. Verdict: NEGATIVE for MP naval visual-state replication. MP has no ships to learn from.
- N2, no other caller of the group volley functions. METHOD: `xrefs_to` (code and data) of `sub_1C71960` (2: 0x17249E5,
  0x1747CA0), `sub_1C71A20` (1: 0x1724C72); `find_bytes` of their pointers was not run, but `xrefs_to` reports data refs and
  shows none. COVERED: direct calls and data references. Not covered: computed targets with no data reference (none known in
  this engine). Verdict: NEGATIVE with that caveat.
- N3, the AI combat fire caller. METHOD: read all 11 `sub_11D4A50` callers by name/role and `sub_11D4B40` (1 caller), and
  `sub_10828B0` posters `sub_13C4290` / `sub_13C4380` (type 5, ammo). Method-id globals 4E21BCC / 4E21BD0: xrefs = the
  registration, the init and one dispatcher each. COVERED: code xrefs only. Statechart data graphs (forge) not read. Verdict:
  UNPROVEN which route AI fire takes. R2 does not depend on it.
- N4, the caller of WatercraftElement OnHit (`+0xB0`). METHOD: `find_bytes` `FF 90/92 B0 00 00 00` (0 hits); `8B 90/82 B0
  00 00 00` (91 + 62 hits, only the 0x1721xxx cluster and 0x172ABD8 read: not it). COVERED: those two encodings. Not
  covered: `call [reg+0B0h]` with ecx/ebx/esi/edi, `mov reg,[reg+0B0h]` with other registers, and the other 150 hits.
  Verdict: UNPROVEN.
- N5, a sail visual inside `sub_1220960` for AI ships. METHOD: decompile; gate `+0x398` (IsPlayerShip), reflected name
  `PlaySoundWithSailStateChangedE3` for `+0x3AC`. Verdict: the block is player-only (NEGATIVE for AI ships). That it is sound
  only is UNVERIFIED (`sub_6FC9A0` not followed).

## UNVERIFIED
- Which writer the sail cloth follows (SailManager `+0xBC` vs the `+0x154` objects' `+0xB8`); that `+0x154` holds
  WatercraftSail. S-sea-aboard SA judged a `+0x314` read-back, not the cloth.
- That a bound hull's own AI fires on its own on the guest today (expected: its navigation and statechart run; not measured).
- That AI fire uses the BCC/BD0 methods only (other ids 4E21BC4 `sub_18FC770`, 4E21BC8 `sub_18FC800`, 4E21BD8
  `sub_18FC9D0` exist; their callers are player / scripted code, read by name only).
- Element order equality between the host's ship and the guest's bound hull (same class, maybe another template). The
  count check is the guard.
- That deck fire and smoke are destruction-stage FX.
- Bow splash on drive-off hulls; sinking visuals beyond pose and state.
- Ship class 8 takes another branch in order case 0 (post `dword_4DE1B1C`), so `sub_11D4A50` does not fire it; class 8 is
  unidentified.

## Next
1. One static pass on the sail cloth: who reads the `+0x154` objects' `+0xB8` and SailManager `+0xBC` in a render or
   animation update. Then build R1 at `sub_1A64880` with a `[Coop]` flag (default 0). Pre-register: read back
   `+0x314` / `+0xCC` / `+0xB8` on bound hulls against the host's values. Control: the flag off.
2. R2 probe build (host only, log only): count calls to the three implementations per streamed AI ship in an AI fight.
   That decides N3 live. Then the replay with a re-entrancy flag and an oracle: per host volley, one guest volley on the
   same NetId within 0.5 s (`out == 1`), and 0 guest-only volleys from bound hulls.
3. R3: host/guest stage lists in the stats line first (read-only differential: two copies, the same ship). Then the write
   with the count guard. PASS when stage vectors are equal on >= 95 % of lines 2 s after a host change.
4. R4 cripple post, judged by S-naval N4 (cripple on both copies).
