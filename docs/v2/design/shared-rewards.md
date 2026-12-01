# Shared naval rewards (`[Coop] SharedRewards`, 2026-12-01)

Goal: when the two players fight an AI ship together (either one's hits, through the Naval relay), both get the game's
own reward for its sink or capture, not only the copy where the ship's final event ran.

Static RE: IDA 9.3 on `D:\AC4-RE\ida\AC4BFSP.exe.i64` (AC4BFSP.exe, image base 0x400000). Every address below is a VA in
that binary. `AC4BFMP.exe` was not opened for this slice: every absence claim below covers **AC4BFSP.exe only**.

## 1. What the engine grants, and where

### 1a. Inventory API (the adder every grant uses)
| what | address | receipt |
|---|---|---|
| inventory handle of an entity | `*(*(ent+0xE8)+0x1C)` | `sub_6F5F70` (cdecl, pure reads) |
| add `count` of `type` | `sub_19DB360(&h, count, type, a5, a6, a7)` | posts message `*0x04E27060`; data xrefs to that global: only `sub_19DB360` and the 3 handler-table builders (`sub_19CC060`, `sub_13E1B00`, `sub_17172D0`) |
| get count / max | `sub_19DB9B0(&h, type, &out)` / `sub_19DB9F0` | thiscall, `retn 8`, 3 = no inventory (0x19DBA20) |
| give helper | `sub_17F1310(type, &playerCell, count, a4, a5, a6)` (cdecl) | player entity `sub_12E7CE0(*0x04DEEDDC, &cell)` (thiscall `retn 4`), then `sub_19DB360(&h, count, type, a4, a5, a6)` |
| our player cell | `sub_12C20A0(*0x04DEEDDC, &out)` (thiscall `retn 4`, +1 ref) | as `sub_12FEB00` at 0x12FEC81 |

Item types (from their uses, names UNVERIFIED): 1 = money (ActionMoney `sub_10A8280`, money chest `sub_FF1800`,
thief `sub_133CE10`); 41..45 = the five cargo goods (the plunder menu's `setCargo`, `sub_1272680`, shows count and max
of exactly these); 56 = crew (`sub_1964290` / `sub_1969630`, stats 508 / 509; `ActionSavePirates`).

### 1b. Sink: the reward is the ship's floating drops, not an inventory grant
- GcLShip statechart: Sinking (desc 0x028E9618, idx 94) state object vtable 0x026A1908; its slot 8 `sub_1236150` ->
  `sub_1235600` is the **Sinking enter**. It
  - logs the telemetry `NAVAL_SINK` (`sub_107EC20`) only when the last attacker is the local ship (0x123578B..0x12358D8);
  - posts `*0x04DEAE3C` and `*0x04DEAE54` on the ship (0x1235BFA, 0x1235C2C) unless state 0x028EA5D0 (idx 124) is active.
- Those enter two **drop states**: desc 0x028EA9E8 (idx 86, factory `sub_11FDE50`, state vtable 0x026A1CA4) and
  0x028EAD08 (idx 89, `sub_11FDF70`, vtable 0x026A1D54). Their slot-8 thunks `sub_120FD30` / `sub_120FD50`
  (`call; retn 4`) run the enters **`sub_1205B30`** (supply) and **`sub_1205E20`** (survivors) (thiscall, this = state,
  GcLShip = state+0xC, no stack args).
- The gate in both (0x1205B39..0x1205B61; 0x1205E28..0x1205E94): `att = cell(GcLShip+0x5D0)` (the last attacker the
  damage path `sub_1220C30` assigns), `local = sub_105B470(*(GcLShip+0x570))` (`mov eax,[ecx+1674h]`, the empty cell
  0x04DD5F8C = none, else the cell's entity: the local player's ship). Pass only when `local && (!att || att == local)`.
  `sub_1205E20` also needs the object behind `*(dword_4E3C820+0x98)` to be null or of kind 6.
- Then one roll of the global LCG (`*0x04DD992C + 4`; seed = 1664525 x seed + 1013904223; roll = (seed >> 8) x 2^-24)
  against the GcLShip's own fields (reflection, `ops/evidence/feature-classes-2026-11-16.md`): +0xFC
  `NavalDropSupplyProbability` / +0x120 `SurvivorProbability`; a pass calls `sub_1205A70` / `sub_1205D60`: the
  SSrvNavalSupplyDrop service (`sub_19AF4D0` offset +/- half the hull length, `sub_19AF5F0` type +0xF8 `SupplyDropType` /
  +0x118 `SurvivorsDropType`, `sub_19AF560` TryDropNavalSupply). The drop floats; the player collects it by sailing
  through it. The survivors' action `ActionSavePirates` (vtable 0x0271E790 slot 22 = `sub_1B49500`) gives crew (type 56)
  below its max, else reales (type 1, `SupplyDrop amount x crew`).
- **Negative: no immediate inventory grant on the sink path.** METHOD: decompiled every code xref of the adder
  `sub_19DB360` (28) and of the give helper `sub_17F1310` (17) and read each caller's context; followed the Sinking enter
  `sub_1235600`, the Sinking update `sub_121F710` (the sunk transition `*0x04DEAD7C`, `sub_107D1D0` removes the ship from
  the player-info list) and the Sunk enter `sub_121F670` (posts a bus event only). COVERED: AC4BFSP.exe; adder callers
  0xFF1800 money pickup, 0xFF3850 a %-income state (not naval-identified), 0x1025430 ActionQuestItem, 0x1045A10
  activity items 47/48/49/65, 0x10A8280 / 0x10A83E0 ActionMoney, 0x10E0C40, 0x132FF70, 0x133CE10 thief, 0x13C0EC0 cheat,
  0x1609B40, 0x1969630 crew event, 0x1B391B0, 0x1B49500 ActionSavePirates, 0x1D09880 gadget retrieve, 0x18E59B0,
  0x18E72B0, 0x17CCE70 (money; callers 0x105AC20, 0x10F5010, 0x1AFAD90 shop sell), 0x17F1310 (callers: 0x12CA5F0 and
  0x19C8010 Kenway's Fleet, 0x17F50E0 boarding plunder, 0x17F1600 / 0x17F1680 generic, 0x1032270, 0x1AFAD90).
  SKIPPED (not decompiled to the end): 0x166C2C0 and 0x1671D70 (add + remove pairs: transfers), 0x1D44B40 (a pickup;
  first 70 lines read). NAMES: the PS3 DWARF names `NavalShipSinkInfo`, `NotifySinkInfo`, `DNA_SendShipSink`,
  `GetMeterIncreaseOnSinkShip` are telemetry / meters; `OnSalvageShip` / `OnSalvageCapturedShip` are the captured-ship
  report UI. Verdict: NEGATIVE for SP (method-solid for the adder family; the item-object adders `sub_19DB2C0` /
  `sub_19DBA30` callers were listed, the naval-band ones read: 0x12E7D70 boarding equipment swap, 0x12E9560, 0x12659B0
  not read: **UNPROVEN** for item objects).

### 1c. Capture: the boarding plunder
- The boarding battle's outcome handler `sub_12FEB00` (its only caller `sub_1302B30`) gives the captured ship's plunder
  at 0x12FEC81..0x12FECA0: `ecx = *0x04DEEDDC; sub_12C20A0(&cell); sub_17F50E0(*(battle+0xDC)+0xE4, &cell, 1)`.
- `sub_17F50E0` (cdecl; **its only caller**) walks the item list (`sub_154F8B0`; item+4 the type, vfunc +80 the count),
  keeps the items `sub_17F1270(type, cell, count)` accepts and gives each with `sub_17F1310(type, &cell, count, 0, 0, 1)`.
- Then the player's choice (`Free` `sub_12F6820`, `Seize` `sub_12FEA00` -> fleet `sub_10A9420`, `Sink` `sub_12F66E0`)
  posts its event (types 18 / 19 / 20, pool `sub_12EBA50`). The boarding (prompt, fight, menu) runs on one copy only
  (phase 5b: the boarding copy), so only that copy's player gets the plunder.

## 2. The rule ("together")
A copy's player **engaged** a ship when its own Jackdaw hit it within `SharedRewardsWindowSec` (default 180 s, the
Naval AI-hit relay's window). engine/pvp records our own hits in the ShipDamageEvent detour (0x012295A0): the event's
DamageSourceEntity (+0x68) is our Jackdaw; host: on its streamed AI ships, guest: on its bound hulls (whose hits are
relayed). The record keeps the ship's netId, so it survives a rebind.

- **Sink**: a copy whose player engaged the ship gets the engine's drop gate passed even when the last attacker is the
  partner's ghost: for the enter call only, the attacker cell is our own ship's cell (the cell the engine compares
  with), assigned the engine's way (+1 ref, exchange; restore by compare-exchange, else release the old cell). The
  engine's own roll and drop then run. Each copy rolls and drops on its own copy; a drop state enters once per sink, so
  **never twice on one copy**. Before: the host's copy dropped nothing when the guest's relayed hit sank the ship (the
  ghost was the attacker); the guest's bound hulls never have an attacker, so its gate already passed (unchanged).
- **Capture**: the boarding copy's plunder items (tapped from `sub_17F1310` while `sub_17F50E0` runs on that thread) go
  to the partner (`kReward = 27`: seq, items; the ship named by sync/ships' boarding state, `[Coop] Boarding`). The
  partner gives each item through the same `sub_17F1310(type, &ourCell, count, 0, 0, 1)` if it engaged that ship;
  each (sender, seq) at most once.
- Not shared: a drop a player collects (each copy has its own drops), the Kenway's Fleet choice, notoriety.

## 3. Oracle
`tools/scenarios/S-rewards.ps1` (pre-registered in its header before run 1), judged by `tools/rewards_judge.py` from
the logs, eligibility derived from the hit lines (not from the module's own verdict). The real boarding plunder needs
a real boarding (the rig cannot fight one): the capture path is exercised with a synthetic plunder through the same
relay, rule and engine give; the tap itself is UNVERIFIED live until a real capture.
