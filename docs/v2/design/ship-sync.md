# Ship sync: same ship type and livery, damage stages, cripple, re-entry (feat/ship-sync, 2026-12-13)

Branch `feat/ship-sync` off `rewrite/v2` 88e0c70. Four `[Coop]` flags, all default 0. Built (Release and DevTools),
unit tests pass; **nothing here has run in the game yet**. Static RE: `AC4BFSP.exe` 1.08, IDA 9.3 on a private copy of
the idb (`D:\AC4-RE\ida-ships\AC4BFSP.exe.i64`); nothing renamed. Leads used: `docs/v2/re/ship-visuals.md` (R3, R4),
`ship-population.md` F8, `spec-loading.md` F6 and the recipe, `design/ghost-appearance.md` (the Jackdaw selector route).
No claim here is about `AC4BFMP.exe`: it has no naval classes (`ship-visuals.md` N1, `ship-population.md` N3).

Already working before this branch (not redone): host-owned AI ships streamed and bound / replayed on the guest
(`AiShips`, `ShipReplay`), hull / max / cripple flag / sinking in the stream (`Naval`, `NavalMaxMirror`, PostSink),
sails (`ShipSails`, built 2026-12-10, default 0), the partner's Jackdaw look (`PeerShipLook`), broadsides of the
partner's Jackdaw (`PeerShipFire`), crew on deck (`CrewDeck`), the late ghost / fast-travel / duplicate-crew fixes.

## 1. Same ship type and livery: `[Coop] ShipLook` (1 apply, 2 measure only)

What decides a ship's look (IDA, decompile):
- The ship build slot `sub_1996AB0` calls `sub_46D8E0(params)` and takes its return as the built ship (`sub_468830`,
  then `sub_5001A0` on it): `sub_46D8E0` returns the entity.
- `sub_46D8E0` builds from the handle at `params+0x4C` (0x0046D8E9), which is the `+0x10` builder handle of the
  RowSelector embedded at `params+0x3C`; it builds `obj->vt[0x44](obj, &out, params+0x3C)` (0x0046D926) and then clears
  the selector unless `params+0x94 & 1` (0x0046D948).
- The template step `sub_46D6F0` (slot 32): with group tags at `params+0x30` it asks the tag database (`sub_7E9980`) and
  stores the template handle at `params+0x88` (0x0046D7BD) and the selector it returns into `+0x3C` (0x0046D80D); with
  no tags `+0x88 = +0x10` (0x0046D858) and `+0x14` is copied into `+0x3C` (0x0046D8B7). Prepare (slot 33 `sub_465820`)
  picks the row from `+0x3C` (`sub_5FD690`).
- So the look is fully named by: template id (`params+0x88`), builder id (`+0x3C`'s `+0x10`) and the selector's group
  tags (`+0x1C`). Handle ids are the container's `+0xC/+0x10` (`spec-loading.md` F6). Group-tag keys cross copies through
  the registry `[0x02AC2704]` (`ghost-appearance.md`).

Built:
- `engine/spawnlib` `DetBuildParams` (the existing read-only detour on 0x0046D8E0, shared with PeerShipLook) reads those
  three for every `SpawnShipParams` (vt 0x0270A538) build, calls the original, and pushes `{entity, ids, keys}` into a
  64-slot ring (job thread, memory reads only). `sync/ships` pumps it each tick into an entity -> look table (both copies).
- Host: per streamed AI ship, `kShipLook` (record 30) on (re)track and every 5 s.
- Guest, replay: `WantShip(cls, netId, &look)`; on the clone, `SetAiLook` does the Jackdaw route with the host's ids:
  tags cleared `sub_415E80(params+0x30)`, `sub_469CC0(params, &hcTemplate)`, then a RowSelector duplicated from the clone's
  own `+0x3C` with `+0x10` = the host's builder handle and `+0x1C` = the host's keys (`shiplook::MakeSelectorWith`), set
  with `sub_872BF0`. Handles by id via `sub_A0BE50(0x04DD5FA0, lo, hi, 0)`, **only when already resident**; our refs go
  back the engine's way (`lock xadd [hc+8],-1`, `sub_A0C160` at 0; 0x0040E72D..0x0040E745). Not resident or a key unknown:
  the clone builds by class as before (`replayMiss`).
- Guest, bind: with 1, a same-class hull whose own build had another template is skipped (so a replay is asked instead).
- Oracle line per bound pair: `[ShipLook] pair <netId> ... host tpl/sel/keys/hash | local ... | eq`.

## 2. Damage stages: `[Coop] ShipDamage` (1 apply, 2 measure only)

The engine's own save / restore of every element's stage (`ActionShipDamageState`, mode 0 `sub_199E100`, mode 1
`sub_199E250`; decompile + disasm): a 1 KiB on-stack handle list `{buf[0x400]; data; cap|flags = 0x8100}`,
`sub_5001A0(ecx = ship, &{data, cap})` (children, recursive), per child `sub_5200C0(child, sub_1711360())` (=
`*0x029DFB6C` = WatercraftElement class info 0x029E3208) -> element, `+0x18` destruction, `+0x4C` stage; release
`sub_121CCD0(&buf)`. Restore refuses on a count mismatch (0x199E2CC) and sets stages with `sub_19D4910(destr, stage)`
(thiscall, retn 4: `+0x4C = stage`, then `sub_18D1010` applies the stage's entry to `destr+0x1C0`).
The build `sub_1996AB0` removes unused elements (`sub_52B730`), so two builds of one class can differ.

Built (`engine/shipstate`): `Read` walks exactly that way and returns the stages plus a layout signature (FNV over each
element's component vtable and whether it has a destruction object); `Write` walks again and, only when count and
signature equal the host's, calls `sub_19D4910` on the differing elements **before** the list is released (as the
restore does). Host: read 4 Hz per streamed ship, `kShipDamage` (record 31, two stages a byte) on change and 1 Hz. Guest:
apply 4 Hz (not during our own boarding of that ship). Repairs (stage decreases) are applied too.

Fire / smoke on deck: no separate "burning" state was found (find string `Burning`, `OnFire`, `Fire_`: 0 hits; the PC
has the class `DestructionTriggerFXData`, string 0x01E6FD70). The stage entry applied by `sub_18D1010` is the only
per-element visual switch found; that deck fire and smoke are part of it is **UNVERIFIED** (the live test watches it).
Sinking: already the engine's sink event (PostSink) plus the host's pose; not changed here.

## 3. Cripple: `[Coop] ShipCripple`

The hull setter `sub_1225A10` posts `*0x04DEAD5C` (Normal -> Incapacitated) through `sub_A014A0(this, id, 0)` at
0x1225C33 only when its attacker gate `v24` holds, which on the guest it may not (`ship-visuals.md` R4). With the flag,
when the host's ship is crippled and the bound hull's statechart reads neither crippled, sinking nor sunk, the guest posts
that event once (`engine::naval::PostCripple`; re-armed when the host's flag clears). Needs `Naval` and `Boarding` (the
statechart reads, `InitStates`).

## 4. Re-entry without a second ship: `[Coop] ShipReentry` (+ `ShipReentryParkSec`, 180)

Before: a host ship past the radius + 300 m sent `kShipGone` and lost its NetId; coming back it got a new one, so the
guest removed (ours) or released (its own) the old hull and bound or built another.
Built: the host remembers `{entity, NetId, class, World}` while the ship stays on its naval list and sends `kShipGone`
with one byte `1` (left the radius); the same entity coming back reuses the NetId; a remembered ship that leaves the list
(or World) gets a plain `kShipGone`. The guest parks the hull for that NetId (no drive, no mirror, still bound so no
other record takes it), and on the next `kShip` record of that NetId drives it again with a fresh buffer; look and damage
are re-sent at once by the host (forced on every (re)track). A park that runs out, a hull the engine removed, or a world
reload ends it as before. Old guests read the one-byte `kShipGone` as gone (compatible).

## UNVERIFIED (each needs the live run)
- That `params+0x88` / `+0x4C` ids of the host's build are resident on the guest when it replays (same zone data is
  expected on one save; `replayMiss` counts the misses). No load is ever started by us.
- That the duplicated selector with the host's builder and keys picks the same rows on the guest (the Jackdaw route is
  live-proven with the player's own selector; the AI route copies the clone's `+0x8` / `+0x14` arrays, whose meaning is
  not read; the host's counts are captured as `c8` / `c14` but not sent).
- That element order is the same for the same template on both copies (the signature guards every write).
- That deck fire / smoke follow the stage entries.
- That a parked hull far from both players is not culled by the guest's engine before the ship comes back (if it is,
  the loss path ends the park and the old behaviour resumes).

## Test plan (pre-registered 2026-12-13, before any run; judge `tools/shipsync_judge.py`)
Two copies on one PC, the sea save, the host and guest Jackdaws within 300 m, the existing sea rig (S-naval set-up),
build = this branch's DevTools ASI, the default ini plus the flags below. Each arm's logs are judged with
`py -3.14 tools/shipsync_judge.py <host log> <guest log> [ranges]`.

| arm | flags (both copies) | what to do | PASS |
|---|---|---|---|
| A1 look | `ShipLook=1` | sail 10 min through AI traffic (replays happen) | L1 True (eq on 100 % of >= 5 known pairs, unknown <= 10 %); 0 crash contexts |
| A0 look control | `ShipLook=2` | same | L1 shows eq < 100 % (else the check cannot discriminate: report, do not credit A1) |
| B1 damage | `ShipDamage=1` | the host fires on 3 AI ships until masts / sails break, then cripples one | D1 True (>= 3 host changes, each written within 2 s, 0 layout mismatches); look at a frame of a damaged ship on both copies (weakest check, confirmation only) |
| B0 damage control | `ShipDamage=2` | same | guest `differ` lines after host changes (D1 False) |
| C1 cripple | `ShipCripple=1` (with B1) | the host cripples 2 ships | C1 True (each within 1.5 s) |
| D1 re-entry | `ShipReentry=1` | the host sails 1.5 km away from an AI ship and back within 3 min, twice | R1 True (>= 1 park -> reentry cycle, 0 second binds / builds); R2 True |
| D0 re-entry control | `ShipReentry=0` | same | R1 n/a (no parks); count of `[Ship] bind` for the returning ship rises (a new NetId) |

Not judged here: sails (`ShipSails`, its own oracle), AI broadsides on the guest (`ship-visuals.md` R2, not built),
bow splash / wake (input unread).
