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

## 5b: boarding (to map)
See the open section below; the plan is the coop-model rule "the boarding player owns the target ship and its crew".

## 5c: forts (not started)
Owner by distance; capture state host-authoritative (coop-model section 4).
