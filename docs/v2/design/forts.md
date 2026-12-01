# Forts: tower hits across copies and the land capture (2026-12-01)

Follows `phase5-naval.md` 5c. Binary: AC4BFSP.exe 1.05 (IDA, `AC4BFSP.exe.i64`). Tags: VERIFIED = bytes or decompile read
this session; UNVERIFIED = inference; LIVE = seen in a run (with the run named).

## 1. Where the forts are (finding one for the rig)
- The world map's fort icons are `MapIconFort` objects (VERIFIED): vtable 0x026C3A88, whose slot 5 `sub_14262F0` returns
  `off_296BA70` -> classinfo 0x0296EE88 "MapIconFort" (size 0x60, base MapIcon). Its ctor at 0x01454AE0 calls the MapIcon
  ctor, writes the vtable at +0, clears +0x50 (PlayerAtLocation) and builds a callback object at +0x54 (vtable
  0x026CB5F8, +0x58 = the icon, +0x5C = 0x01443020).
- MapIcon (classinfo 0x028B8048, reflection): +0x04 Position (Vec3), +0x10 PositionOffset (Vec2), +0x20
  MapIconSettingsData, +0x24 Entities (SmallArray<Handle>), +0x3C Key (MapMarkerKey).
- `tools/oneoff/fort_icons.py --pid <pid>` lists every live `MapIconFort` (vtable at +0 and the ctor's +0x54 / +0x58 pair)
  with its Position. Positions: see section 4 (scouting run).

## 2. The tower hit path (re-checked this session)
- Handler `sub_17FA3D0` (thiscall; `ctx+0xC` = the tower, a GcLNavalTowerACGA) VERIFIED:
  - it acts only when the tower's settings (weak pointer `tower+0x138`) resolve and the event's TowerEntity (+0x38) is
    the tower's entity (`tower+0x174`) (0x017FA3EA..0x017FA434);
  - type 4 (+0x40): `sub_17E5DF0(tower, health - settings.min)` - the tower dies outright (0x017FA46A);
  - type 3 (DamageTower): damage = +0x4C; with an attacker (+0x34) other than the tower itself: ammo (+0x54) 4 goes
    through `sub_17D9490` (a cap); otherwise `sub_17F9700(tower, attacker, volley)` zeroes a repeat of the tower's last
    recorded (attacker +0x1C8, volley +0x1CC) pair, else `sub_17D9490` caps the damage and, when it capped, records the
    pair (0x017FA4BE..0x017FA54E). Then `sub_17E5DF0(tower, sub_45ACB0(damage))` (0x017FA572). Player-ship attacker
    (`sub_11DDED0`) extras: the fort manager's counters and the TowerDestroyed / damage voice-over (0x017FA58A..0x017FA7B2).
  - Health +0x16C, settings max +0xCC / min +0xD0 (the clamp), IsFortTowerDisabled +0x2E3 (reflection).
- A replayed hit therefore needs a volley id that differs from the tower's last capped one (the original's id is kept;
  dev hits use 0x7E5C0000 + n).
- The fort (GcLNavalFort, classinfo 0x02A18520) message handler `sub_18A2D00` case 8 (a tower destroyed), VERIFIED:
  TowersAlive (+0x118, u16 count +0x11E) RemoveAt, `TowersRemaining` (+0x10C) decremented; from 1 to 0 the fort's
  statechart gets `dword_4E1F0DC` (0x018A317E): **TowersRemaining == 0 is the fort destroyed**.
- The fort's own NavalFortEvents (`sub_189D510`: types 0 and 10, the fort entity at +0x3C) never target a tower, so a
  tower is not seen by the handler before its first hit: the census below finds them.

## 3. Built for the test (this branch)
- `engine/fort Census(center, radius)` (game tick): every world entity within the radius (2D): a tower
  (`sub_1092CD0(e, 0)` with `+0x174 == e`) joins the known towers; a fort (`sub_11D9380(e, 0)`, cdecl, returns null for an
  entity without one, 0x011D938A) is read once (`+0x60` Self, `+0x74` FortPhaseCounter, `+0xA0` DiscoveryDistance,
  `+0xAC`/`+0xB0` detection range, `+0x10C` TowersRemaining, `+0x11E` TowersAlive count).
- The census finds the fort through its FortTowerManager (section 4: these forts have no GcLNavalFort object):
  GetComponentByType (0x005200C0) with the classinfo at `*0x02A8BFC4` (= 0x02A911C0, getter `sub_1B6FC30`), and reads
  +0x08 entity, +0x0C FortRange, +0x32 tower count, +0x3C / +0x40 the player's hits and damage, +0x60 target type, +0x81
  PlayerShipInFortRange, +0x83 FortIsDestroyed. `sub_1BA0500` (the manager's Update) sets +0x83 once every runtime tower
  is null or in state 6 (0x01BA0541..0x01BA058E), VERIFIED.
- `sync/forts` runs it every 5 s within 1.5 km of our Jackdaw (only with `Forts=1`) and logs `[Fort] fort ..` and
  `[Fort] track tower .. health h / max min m disabled d` with host time. The dev test (`[Dev] FortTestHitSec`) hits the
  live tower with the lowest max (a disabled one or one at its floor is skipped), once the partner's ghost has been
  within 1 km for 20 s.
- A received hit whose tower is not loaded here yet is retried every 1 s for 30 s; with no ghost of the shooter's
  Jackdaw it is posted without an attacker (the NavalFortEvent ctor `sub_1359A20` starts +0x30..+0x3C at the null
  handle `dword_4DD5F8C`; the handler's attacker-less path still applies the damage, 0x017FA4B1 / 0x017FA572).

## 4. Scouting (2026-12-01 11:58-12:33, one copy, build 76A7D02B, `Forts=1`; not a measured scenario)
- `fort_icons.py` on the boot (Havana city, the copy at (103.8, -73.8)): 11 MapIconFort, world positions (x, y, z): Dry
  Tortuga (-4031.0, 4083.0, 12.6) (matches the known Dry Tortuga land spot ~(-4035, 4087): the icon Position is a world
  position), (-2365.0, 974.0), (-6524.3, 770.8), (-6160.0, -2349.0), (1087.0, -1797.0), (2577.0, 348.0), (-495.0,
  -3737.0), (3698.0, 4650.0), (-2501.0, -5894.0), (4516.0, -1649.0), (3729.0, -4603.0).
- The world map (pixel scale from Edward at (231,651) = (-4390, 2458) and the Dry Tortuga icon: ~12 m/px, +y north)
  puts the two red fort icons south-west and south-east of the sea point on (-6524, 771) and (-2365, 974).
- `pilot teleport --ship` at sea (LIVE): hops of 880-1480 m held (status 0, the ship at the target within ~25 m after
  2 s, the world streamed). A hop onto land (target (-2770, 1267), Cuba's coast by the map) reloaded the world and put
  Edward on land at Dry Tortuga (the save's checkpoint).
- Dry Tortuga (HUD "naval fort / infiltrate fort"): within 150 m of the icon, no object with the GcLNavalFort
  (0x026FD400), GcLNavalTowerACGA (0x026F7AC0) or FortTowerManager (0x02722048) vtable anywhere in the process (a
  read-only scan of committed RW pages; the same scan finds the MapIconFort objects): no naval defences there.
- The south-west fort: from (-6524, 1471) (700 m north, open water on the map): the census tracked 8 towers (health 300
  x3, 900 x4, 1,000,000 x1; min 0) at (-6455, 753)..(-6420, 838); memory held 8 GcLNavalTowerACGA and one
  FortTowerManager (8 runtime towers, FortRange 500, target type 2, its entity = the fort's centre (-6452.6, 797.0)),
  and **no GcLNavalFort** (also inside the range, at ~350 m). Inside the range the HUD reads "naval fort - fort defenses
  destroyed 0/7", the sea turns red and `PlayerShipInFortRange` (+0x81) is 1; at 678 m it is 0.

## 5. S-forts (pre-registered 2026-12-01 before run 1: `tools/scenarios/S-forts.ps1`, judge `tools/forts_judge.py`)
The park is outside the fort's range (host 678 m, guest 674 m from its centre), every tower within 1 km of the host.
Bars: see the scenario header (V, T1-T4, N0, C, L).

## 6. The land capture
(pending: static map)
