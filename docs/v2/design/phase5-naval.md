# Phase 5: naval combat, boarding, forts (plan and status, 2026-12-01)

Sources: `coop-model.md` section 4 ("5 Naval combat, boarding, forts"), ARCHITECTURE section 9 (S-naval), the PvP
evidence (`docs/v2/evidence/pvp-2026-12-01.md`, the ship damage path), and IDA (AC4BFSP.exe 1.05).

## The damage path (static, IDA)
- A cannon hit is a queued ShipDamageEvent (vtable 0x026A21DC, 0x160 bytes) handled by `sub_12295A0` on the victim's
  GcLShip; it computes the damage and calls `sub_1220C30`, which calls the hull setter (GcLShip vtable slot +0x12C =
  `sub_12279B0` -> `sub_1225A10`).
- `sub_1220C30` zeroes the damage on a player ship (`+0x398`) whose CaptainAtWheel (`+0x39A`) is 0
  (0x1220DD3..0x1220DE8): the player's Jackdaw takes damage only with its captain at the helm.
- `sub_1225A10` holds an AI ship's state machine:
  - cripple: when the new hull is at or below `max x settings+0x58` (settings `sub_163FD20`, cached at `+0x444`) and
    the ship is boardable (`v24`: not a player ship, byte `+0x90` of the object vfunc `+0xB0` returns is set, and the
    last attacker (`+0x5D0`) is absent or passes
    `sub_495F80` / class 7 or 12 / `sub_11BBEF0`), the hull is floored at 1, `+0x7C0` is set, a timer starts
    (`sub_408D70(settings+0x5C)`) and graph event `*0x04DEAD5C` fires;
  - sink: at hull <= 0 graph event `*0x04DEADE0` fires;
  - then `+0xD0` = hull, `sub_1220B60`, hull event 6 (ratio) to the ship's components, `+0x520` = hull.

## 5a: hulls by ownership (`[Coop] Naval`, default 0; built 2026-12-01, commit 10002b3)
- The host owns its AI ships' hulls.
- Guest -> host: a ShipDamageEvent on a bound hull runs nothing on the guest (engine/pvp detour). The guest's own hit
  goes to the host (wire kNavalHit = 15). The host queues the engine's own event on its AI ship, with its ghost of the
  guest's Jackdaw as the attacker, so its gates, armour, AI aggro and cripple rule run there.
- Host -> guest: hull, max and `+0x7C0` ride the kShip record (+9 bytes, only with Naval). The guest's bound hull takes
  the hull through its own setter, so its cripple floor and sink event run on the guest's copy too.
- AI -> players: an AI ship's hit on a partner's ghost runs nothing on the host and goes to that partner (kNavalAiHit =
  16), who queues it on its own Jackdaw with its bound hull of that ship as the attacker. While the host has the guest's
  ghost, a bound hull's local hit on the guest's Jackdaw is dropped (one authority). Outside that range the guest's copy
  decides (UNVERIFIED that the two ranges match).
- Known limits: a real hit without an override takes its base on the owner's copy from the attacker entity there (the
  ghost or the bound hull), not from the shooter's own copy. Cripple needs `v24` on each copy; the guest's bound hull has
  no last attacker, so its `v24` may differ from the host's (a cripple on one copy and a sink on the other is possible;
  S-naval N4 checks it).
- Oracle: S-naval (`tools/scenarios/S-naval.ps1`), N1-N5.

## 5b: boarding (`[Coop] Boarding`, default 0; built 2026-12-01, commit d1f3687)
Static map (v1 code and docs read by an agent, re-checked in IDA):
- The ship statechart: GcLShip+0x40 points to the active-state bitmap; a state's idx is its descriptor's u16 at +0x42
  (static): 91 Normal (0x028E9568), 92 repair wait, 93 Sunk (0x028E95B8), 94 Sinking (0x028E9618), 95 Incapacitated /
  boardable (0x028E96D0); the boarding sub-chart 50 (0x028EA528) with children 48 idle (0x028EA4C8) and 49 boarded
  (0x028EA470). vt slot +0x198 `sub_121F3B0` tests 95 through the pointer at 0x028E9720.
- Events (ids assigned at run time by `sub_11F20D0`; read the dword at the global): 0x04DEAD5C 91 -> 95, 0x04DEADE0 -> 94,
  0x04DEAD7C 94 -> 93, 0x04DEAE0C 48 -> 49 (target), 0x04DEAE04 49 -> 48, 0x04DEAE08 (posted on the attacker).
- `sub_122DF00` (NavalOrderEvent on a GcLShip, order at +0x34): BoardingPhase (7) posts 4DEAE08 on the attacker and
  4DEAE0C on the target; BoardingOver (12) posts 4DEAE04 and, on the target, by outcome (+0x98): 4 the sink event
  (0x122E1DA), 1 / 2 / 8 the spawning request's release (`sub_48C770(*(*(ent+0xE8)+0x60), ent)` -> `sub_79BA20`,
  0x122E28B..0x122E2B0).
- The start is client-local (prompt `sub_1961790`, ShipBoardingEvent `sub_1960430`, GcLBoardingBattle `sub_12FD2E0`);
  six objectives on GcLBoardingBattle (+0x60..+0x74, State at +0x04); outcome dispatch `sub_12FEB00` (Free / Seize /
  Sink).
- The crippled-ship handler `sub_1205280` sinks a ship > 1000 m from the local player's ship (0x01205379).
Built:
- KeepCrippled (with Naval): that sink is skipped while a partner's ship is within 1000 m.
- A boarding (idx 49) on either copy crosses (wire kBoard = 17): the boarding copy runs it alone (the guest stops
  driving and mirroring that hull, the host holds its crippled ship); the outcome (4 sink, 1 gone) is applied on the
  other copy through the same engine routes.
- Not synced: the battle itself (crew, objectives) on the other copy; the boarding player's partner sees the ship
  grappled from the stream. Oracle: S-board (plumbing with the sub-chart's own events); a real boarding is the owner's
  test.

## 5c: forts (static map 2026-12-01; not built)
Static map (an agent's IDA pass, re-checked for the hit path; v1 `src/fort_*.cpp` facts were never verified live: its
census found 0 forts):
- A cannon hit on a fort tower is not a ShipDamageEvent. The shot routine `sub_122B2C0` finds the tower behind the hit
  entity (`sub_1092CD0(ent, 0)`, a GcLNavalTowerACGA) and posts a NavalFortEvent (vt 0x026B52AC, 0x60 bytes, pooled by
  `sub_1082950`) on the bus: `sub_1250230(ev, towerEnt+0xC8)` (+0x38 TowerEntity), `sub_11AFCF0(ev, shooterEnt+0xC8)`
  (+0x34 Attacker), +0x40 = 3 (DamageTower), +0x10 position, +0x20 direction, +0x54 ammo, +0x4C damage, +0x58 a flag;
  `sub_649FE0(ev, sub_128C890())` (0x122B682..0x122B732).
- The tower's handler `sub_17FA3D0` (ctx+0xC the tower; accepts ev+0x38 == tower+0x174) applies type 3 through
  modifiers and `sub_17E5DF0` (health +0x16C, settings via +0x138: max +0xCC, min +0xD0); at the minimum the tower's
  statechart goes Disabled (state 6). Player-only extras (attacker's GcLShip +0x398, `sub_11DDED0`): the fort
  manager's counters +0x3C / +0x40 and the crew voice-over (`sub_1B94BB0` sends TowerDestroyed to the attacker).
- FortTowerManager::Update `sub_1BA0500` sets +0x83 FortIsDestroyed when every runtime tower is in state 6; the
  GcLNavalFort statechart (`sub_187DEB0`) then swaps the intact / destroyed models and raises AAE_NavalFortCaptured.
- Not found: the commander kill / flag raise (the land capture), an owner-faction write, a fort list (v1 walked
  GameplayCoordinator components).
Plan: replay each player's tower hits on the other copy through the same bus post (the tower found by position:
entities within a few metres, `sub_1092CD0`, tower+0x174 == ent), with our ghost of the shooter as the attacker, so
both copies run the native tower -> fort cascade from the same hits; the player-only counters stay with the shooter's
copy. The land capture rides the existing guard and kill sync (UNVERIFIED for the commander). A live test needs a fort
reachable by the rig (none known near the Havana sea point).

Lead (2026-12-01, the soak's regroup frame `%TEMP%\sea_route_<pid>.png`, game-only): the world map around the Havana
sea point (map label (235,649)) shows three red fort icons within ~2 screens (one ~130 px north of the cursor at the
default zoom). Two label/position pairs give ~14-17 m per map unit (UNVERIFIED: (235,649) ~ (-4410, 2455) arrivals,
(203,639) ~ (-4884, 2286) at map open). A fort test needs its world position: read the label on the icon, then a ship
teleport (pilot `teleport --ship`, UNVERIFIED at sea) or a sail.

## 5d: the partner's broadsides on the ghost (`PeerShipFire`, built 2026-12-01)
Static map (IDA, this session):
- `sub_1962290` is the player's naval fire handler: it posts a NavalOrderEvent (pool `sub_10828B0`, +0x34 type 0,
  +0x48 1, +0x44 side = the ship's vfunc 140, its aim side) and calls the fire signal `sub_18FC890(&statechart, side, 5,
  2, 0, 1, &out)` itself.
- `sub_11D4A50(GcLShip*, side, char force)` is the scripted fire order (11 callers; ambient fire `sub_1231A30` passes a
  random side 0-3): a NavalOrderEvent with +0x48 2; the GcLShip handler `sub_122DF00` case 0 (event ship == itself, +0x48
  != 1) calls `sub_18FC890(side, 5, 2, force, +0xC2)`.
- `sub_18FC890` (thiscall int* statechart = `*(*(ent+0xE8)+0x1C)`, 6 args, retn 18h) dispatches signal `dword_4E21BCC`;
  the cannons then fire per cannon through `sub_1CB4930` -> `sub_1CB29B0` (projectiles `sub_1548620`; cannon +0x38 bank,
  bank +0x64 ship entity).
Built: the detour on `sub_18FC890` relays our own ship's calls (side, force, flag); the other copy calls `sub_11D4A50` on
its ghost. Hits by a ghost apply nothing (engine/pvp). S-shipfire pre-registered (F1 capture, F2 relay, F3 the ghost's
own signal). UNVERIFIED: that a pad broadside's side means the same to the order path, that the engine-built ghost has
cannons.
