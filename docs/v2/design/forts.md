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
Bars: see the scenario header (V, T1-T4, N0, C, L); runs and amendments there and in
`docs/v2/evidence/forts-2026-12-01.md`. What the runs established (LIVE):
- The replay works: run 4 sent and replayed 78/78 hits (lag ~9 ms), the 7 normal towers fell on both copies with the
  same health (0.00, disabled 1), and the guest's towers never lost health without a replay (N0, every run).
- **The engine's end of the naval fight is not FortIsDestroyed on a lasting manager:** on both copies the fort's
  FortTowerManager and all 8 towers (the 1,000,000-health core tower too) leave the world within ~6 s of the 7th normal
  tower's fall (run 4), with the ships ~900 m away. The HUD counts 7 ("fort defenses destroyed 0/7"); the core tower is
  not hit by the player. The build now watches each manager every tick (FortIsDestroyed 0 -> 1, the manager's vtable
  gone) and T4 reads that end (amendment 4).
- The ghost of the partner's Jackdaw is rebuilt constantly at this spot (run 2: 75 builds, 74 lost at ~46 m), so a
  replay cannot rely on it: 79 of 82 replays in run 3 landed without an attacker.
- The Jackdaws drift (under sail) 80-170 m per 10-20 s after the travel; a copy whose ship is ~1.3 km from the fort
  unloads its towers (run 3). The rig keeps them parked.

## 6. The land capture (static map; an agent's IDA pass, the load-bearing parts re-read by me)
Full notes with every address: the session notes `forts-land-capture-re.md` (side-session notes folder of this task).
- **No engine call captures a fort.** The capture is the fort's data (its coordinator / Domino logic and data actions),
  run after the commander's death. The exe has no commander concept (NEGATIVE, METHOD: the reflected fields of
  GcLNavalFort 62/62, FortTowerManager 22/22, GcLNavalTowerACGA 37/37 have no NPC handle; the crc32 of
  Archetype_/IdleSubType_/OutfitType_/BountyVictim_Commander as LE dwords: 0 hits in AC4BFSP.exe and in AC4BFMP.exe;
  COVERED: those layouts and the whole of both images for those four values; NAMES: not used). The flag: only a prompt
  type `ControlType_LowerFlag` (enum value 0xB4) exists; whether a fort uses it is data (UNVERIFIED).
- **What "captured" means to the engine** (VERIFIED, decompile of `sub_1B84CC0`): a fort's towers spare the player when
  the FortTowerManager's target type (+0x60) is not 0 (PlayerShip) and not 2 (Faction) with the player's faction listed,
  and no runtime tower's +0x3B0 says so (0x01B84CF4, 0x01B84D29). Its users: the friendly / enemy range voice-over
  (`sub_1B94710` posts NavalFortEvent 25 PlayerEntersFortRangeFriendly vs 26 Enemy), a ship sunk by a friendly fort
  (`AAE_PlayerOwnedNavalFortSunkShip`, 0x01235904), the tower's own target test (`sub_17E6310`).
- **The only writer** of +0x60 besides the init reset (`sub_1B9B230` copies the Initial params and clears +0x83,
  0x01B9B23D / 0x01B9B367) is `sub_1B9B3E0` (VERIFIED disasm: thiscall, 12-byte params by value then the interrupt
  flag, `retn 10h`; each runtime tower gets `sub_17FAAF0`, then +0x60 = type (0x01B9B44D) and the faction list copied;
  the params' array is freed by `sub_17EA190` -> `sub_1827C60`, which frees nothing for a null array, 0x01827CA1). It is
  reached only from `ActionFortTowerManager::Execute` (`sub_17F8BF0`, VERIFIED: the manager = GetComponentByType(the
  action's vfunc +0x4C entity, FortTowerManager); case 2 SetTargetParamsOnActiveTowers with ApplyOnAllTowers (+0x40)
  -> `sub_1B9B3E0`; case 4 DestroyAllTowers -> `sub_1B94670`). Nothing in the exe builds that action: data only.
- Persistence: the runtime state resets on init, so a capture must be re-applied by the data on load (UNPROVEN which
  container saves it; the fort's +0x8C "CaptureFort" container only drives the HUD).
- The other capture effects (guards' faction `ActionFactionSet`, the map icon `MapMarkerSetFactionStateEvent`, fast
  travel) are data objects too (their vtables are referenced only by their ctors / dtors).

### The sync ([Coop] FortCapture, default 0; built)
The faithful replay is the cause: the commander's death reaching the partner's copy, whose own data chain then does
everything (towers, guards, map, save). The kill sync (Guards=2) may already carry it (UNVERIFIED). FortCapture is the
guarantee for the part the engine tests:
- The Execute vtable slot (0x026F7A50, `hooks::PointerSlot`, expects 0x017F8BF0) notes every ActionFortTowerManager
  run with the manager's friendly test before and after. A run that turns our fort friendly (0 -> 1) is our capture:
  `kFortCapture` (wire 33) carries the fort's position, the target type and the faction count.
- The partner waits 10 s (its own chain may run from the replicated kill), then, if its copy of that fort (the
  FortTowerManager within 1 km of the position) is still hostile, calls the same writer `sub_1B9B3E0(mgr, {type, no
  factions}, interrupt 1)`. A Faction target is applied as None (1): the faction list is not sent, so a captured fort on
  the partner spares the players but does not shoot at the factions the capturing copy's fort targets.
- Limits: the map icon, guards' faction and save follow only through the partner's own chain; the init reset undoes an
  applied capture when the fort streams out and back in (the census would see it hostile again; not re-sent).
- Oracle: S-fortcapture (`tools/scenarios/S-fortcapture.ps1`, judge `tools/fortcapture_judge.py`), pre-registered
  before its first run.
- After S-forts run 4 (the naval fort's manager leaves the world when its defences fall) the capture may not show on a
  manager at all. Two more signals are built: the census sends a capture when it finds a fort friendly that it saw
  hostile (a new manager at the same place, e.g. allied defences rebuilt by the data), and the world map's fort icons
  (MapIconFort, found once by a worker-thread scan of read-write pages; vtable and the ctor's +0x54 / +0x58 pair) are
  logged within 3 km every census with their settings handle (+0x20), flag bits (+0x2C), key (+0x3C) and
  PlayerAtLocation (+0x50), and "CHANGED" when any moves: S-fortcapture run 1 shows what a capture changes there.
- Live so far (`docs/v2/evidence/forts-2026-12-01.md`): S-fortcapture runs 1-2 could not stage the capture: a teleport
  of the player onto the fort's ground (a ground hit at z 17.26 by a tower) reloads the world within ~10 s (2 of 2), so
  the commander was never reached. The fort's icons split into two kinds (settings 0F5EAD98 / flags 23081009 on Dry
  Tortuga and (2577, 348); 0F5EADAC / 23081809 on the hostile forts): a lead for ownership, UNVERIFIED.
- Next (the owner's test, both copies with `Forts=1 FortCapture=1 PeerShip=1`): take a fort by hand (sink its 7
  defences, land, kill the commander) and send the two logs: the `[Fort] action` / `capture` / `icon .. CHANGED` lines
  say which signal a real capture gives, and whether the partner's copy follows (its own chain through the kill sync,
  or the sync).

## 7. The land capture, live (2026-12-06, the owner's save, play73 / play74)
The owner's save is mid-capture of the naval fort at about (-4030, 4045) (Dry Tortuga region, map icon (-4031, 4083)): the
defences are down and the HUD reads "kill the fort's officers 0/1". Mapped by hand (recon session, then S-fortcapture-owner):
- **No manager before the capture.** With the defences down, neither copy has the fort's FortTowerManager in the world
  (census forts=0 the whole time); the map icon's settings / flags (086CAD98 / 23081009) do not change with the capture.
- **The chain:** the officer is one of three Templars at ~(-4000, 4022, 27.6) -> "reach the war room": its door prompt
  "open door" (B) shows inside at (-3996.5, 4047.5, 34.9) (the marker was triangulated from three HUD distances) ->
  "kill the fort's Commander" (in the room) -> his death plays the capture: cinematic, autosave, the world map.
- **After the capture** a new FortTowerManager is in the world on the capturing copy: 3 towers, friendly 1, destroyed 0.
- **The sync as built missed it:** its census rule wanted the fort seen hostile first. Now (d704ae13) a first sight that is
  friendly with the player ashore within 250 m also counts and is sent; run 2: the host sent it in the same census pass.
- **The partner's copy has no manager to apply it to** (its fort is still in the defences-down state of its own save):
  the capture is kept for the session and applied when a census there sees that fort hostile. That late apply, the
  partner's map icon and its save are not shown live; the partner's own chain (officer, war room, Commander) still
  decides its save. UNVERIFIED: whether a kept capture applied to a hostile manager survives that manager's reload.
- **S-fortcapture-owner run 6 (play75 asi f00b221e): K0, K1, KS, K3 True, 0 crash contexts; FAIL on L only.** The rig
  plays the whole chain (amendments 3-5: ship back to its save spot, the door tap repeated, B taps until the capture's map
  closes). The host sent the capture 2 us before its census logged the fort friendly; the guest kept it. L: the capture's
  world map pauses the host's game (~8 s), the guest's presence records stop for over 5 s, and no reload follows, so the
  L6 reload exception does not cover it. Any map or menu that pauses a copy does the same; open (owner's call).
