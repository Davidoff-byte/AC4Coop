# Travel together (2026-12-01)

Keys: `[Coop] TravelFollow` (0 off, 1 told + keys, 2 also follow at once), `[Coop] TravelKey` (a virtual-key code), both
default 0. Code: `v2/engine/travel.{h,cpp}`, `v2/sync/travel.{h,cpp}`, `v2/sync/travel_wire.h`, the cross-world branch of
`v2/sync/regroup.cpp`. Oracle: `tools/scenarios/S-travel.ps1` + `tools/travel_judge.py` (pre-registered below).

## Problem

The partner's body and ship exist only while both copies are in the same World (`sync/avatar` despawns on "other world";
the pose carries `worldId` = `ManagedObject::GetObjectID(World)`). A fast travel moves only the traveller: the other
player is left behind, often in another World (Havana city and the open sea are separate Worlds: the Havana boot save
stands at about (107, -77), the sea point at about (-4495, 2490)).

## Static map (IDA, AC4BFSP.exe; copy of the shared IDB at `D:\AC4-RE\ida-travel\`)

| what | where | read |
|---|---|---|
| FastTravelManager | `*(0x04E376F4)`, vt `0x0271A5F8` | +0x8 handle array of entries, u16 count +0xE, +0x12 FastTravelDisabled (byte; writers `sub_1781690` / `sub_17816A0`; reader `sub_1431E10`) |
| FastTravelEntry | vt `0x02719DA8`, 0x20 B | +0x8 EntryName (wchar_t*; `sub_1A91DC0` wcscmp), +0xC TargetWorld, +0x10 ReferenceEntity, +0x14 Portal, +0x18 Profile (handles), +0x1C Locked (`sub_1ABED30` writes it). Reflection names as in `docs/evidence/fast-travel-and-havana-2026-11-22.md` |
| handle | `sub_A0BBF0` (HandleContainer insert) | +0 object, +8 bit 31 loaded (`obj = h[0] & (h[2] >> 31)`), +0xC / +0x10 the 64-bit ObjectID; null handle `0x04DD5F8C` |
| the world map's confirm | Flash callback `loadFastTravel` (UTF-16 at `0x026CC058`), registered by `sub_14DF800` | handler `sub_14BAF40`: the string is the icon's entity id in decimal (`sub_98FC60`), a handle for it (`sub_A0BDE0`), the entry whose ReferenceEntity has that id (`sub_1A98A10` -> `sub_1A91E60`), refused when Locked, then `FastTravelEntry::Travel(entry)`; then the map closes (page vfunc +0x70) |
| icon state on the map | `sub_14DD550` | an icon is a fast-travel point when `sub_14B58F0` finds an unlocked entry whose ReferenceEntity is the icon's key entity (icon+0x3C); its state is 1 (available) when `sub_1431E10` is true, 6 when not |
| scripted travel | ActionFastTravel vt `0x026AF448`, slot 22 `sub_12CF540` | per FastTravelCommand (12 B): 0 unlock by name (`sub_1AC52A0`), 1 lock (`sub_1AC52E0`), 2 travel: by name `sub_1A989C0` / by reference `sub_1AAAD80` (both clear bit 4 of `*(world+0x8E4)+0x1C` with `sub_11E10C0`, then Travel) |
| **FastTravelEntry::Travel** | `sub_1A91BC0` (thiscall entry, one stack argument it never reads, `retn 4`; prologue `55 8B EC 51 53 56 57 8B F9`) | TargetWorld -> `*(0x04E38128)+0x11D8`, Portal -> `+0x11DC` (refcounted), `sub_447E70(2, 14)` on the game state `*(0x02ABEAE4)`; the target world already current (`sub_550D80`): portal teleport `sub_4965E0` -> `sub_718F70(&Portal)` and `sub_6F2FE0`; else `sub_447E70(0x100, 15)`: the world change |
| "fast travel available now" | `sub_1431E10` (the map page) | false when: `sub_623C90(*(0x02AC1E8C))` != 0; no manager or +0x12 set; `sub_14FE700(*(0x04E04430))`; the page's byte page+4 -> +0x70; `*(X+0x8E4)` present with bit 7 of its +0x1C clear (X = `sub_7EFA90(page+4 -> +0x28)`); `*(0x04DE3788)` byte +0x300 clear and `sub_14256F0` true |
| world id | `sub_550D80` / `0x0054D4D0` (GetCurrentWorld) | the pose's `worldId` is `GetObjectID(World)` = `HandleContainer_ResolveObjectID`: the id of the World's handle. UNVERIFIED until S-travel: that it equals an entry's TargetWorld handle id (the run logs both) |

AC4BFMP.exe (`D:\AC4-RE\ida-travel\AC4BFMP.exe.i64`): METHOD `find_bytes` over the loaded image for ASCII `FastTravel`,
UTF-16 `FastTravel` and UTF-16 `loadFastTravel`; COVERED the whole image; NAMES none: 0 hits (control: the same patterns
hit 12 and 1 times in AC4BFSP.exe). Multiplayer has no fast travel to borrow.

## Design

**Capture (every copy, TravelFollow >= 1).** A FunctionHook on `FastTravelEntry::Travel` (5 stolen bytes) sees every
travel this copy makes: the map's confirm (return address `0x014BAFF3`), ActionFastTravel (`0x01A989F4` / `0x01AAADBD`).
It reads the entry (raw reads) and sends `kTravel` (event 40: ReferenceEntity id, TargetWorld id, seq, source, name) to
every peer. When the detour runs on the tick thread the event is posted from the detour itself (the map's confirm is
followed by the load, with no tick between; `net::PostEvent`'s single producer is that thread); otherwise the next tick
sends it. The thread is logged, so the run shows which path the map's confirm takes.

**Follow.** The receiver finds the same entry by its ReferenceEntity id (a raw walk of the manager with `sub_1A91E60`'s
filters) and calls the original `Travel` through the detour's trampoline: the same engine path as the map, minus the menu.
Our own follow does not pass the detour, so it is not told back (no echo, no ping-pong). It waits (up to 60 s) until
`Allowed()` says yes: `sub_1431E10` without the map-page byte (that byte belongs to the open map, which a follower does not
have); the world object X is taken as the current world (UNVERIFIED: ActionFastTravel passes the world in the argument
where the map passes `sub_7EFA90(...)`, and both read `+0x8E4` of it). A locked entry on the follower is followed anyway
(the partner unlocked it; the engine's Travel does not check the lock) and logged.
- `TravelFollow=2`: at once, on receipt.
- `TravelKey`, or `RegroupKey` while the partner is in another world: on a press, to the partner's last destination while
  the partner is still in that world; else to the one entry whose TargetWorld is the partner's world (Havana has one); the
  open sea has many and none says where the partner is in it, so that is refused with a reason.

**Notice.** While the partner's newest pose names another World: a `[Travel] notice` line (its world, its last
destination, the way there, whether fast travel is allowed now), and with `PartnerMarker` the follow map icon (type
0x29, index 0x7D) on the destination's ReferenceEntity when it is loaded here and is an Entity whose own handle cell
(+0xC8) is that handle. Whether that entity is loaded in the other World is unknown before a run (logged as `its map
entity here %p`).

**Risks.** Travel is called from the player's Human update (our tick), where the engine calls it from the UI or a script:
it only stores two handles and posts game-state requests, so the world change itself happens later in the engine's own
order (UNVERIFIED live). Both copies change World within seconds of each other; that load pattern is the one every
`sea_route` run already makes (both copies travel within ~1 min).

## Oracle: S-travel (pre-registered 2026-12-01, before its first run)

S-link from the Havana boot save, `Coop.TravelFollow=2`, `Coop.RegroupKey=117`, `Coop.PartnerMarker=1`, beside
`tools/scenarios/travel_rig.ps1`; judged by `tools/travel_judge.py`. Phases:
- **F** the host fast-travels Havana -> sea through the world map (`tools/sea_route.ps1`, host only); the guest follows.
- **B** the host fast-travels sea -> Havana (`pilot.py travel go MainFastTravel_Havana`: the hooked Travel, announced
  like the map's confirm); the guest follows.
- **K** the guest's follow is set to 1 (pilot), the host fast-travels Havana -> sea again (pilot, the entry F logged);
  the guest is left in Havana; after 70 s the guest presses the regroup (pilot `regroup`: the key's action). (Run 1;
  amendment 1 below moves K onto land.)

Checks (N = 120 s, M = 50 m):
- **F1/B1/K0** the host's travel line is sent (`sent 1` from the detour, or a `sent from the tick 1` line).
- **F2/B2** the guest logs the receipt and a `[Travel] go (follow)` within 65 s of it.
- **F3/B3** within N of the host's travel line, the guest's `[Stats] travel` shows `same=1` in the host's new world with
  `dist <= M`, and the next two lines too (held).
- **K1** the guest logs `[Travel] notice: partner 0 is in another world` after the host's K travel, without a follow.
- **K2** the guest's regroup press logs `[Travel] go (regroup)`, and within N the guest is `same=1` in the host's world
  with `dist <= M` (and the next two lines).
- **C** 0 crash contexts written in the run; **L** S-link PASS with the L6 reload exception (`tools/link_l6_reload.py`).
- Reported, not judged: the detour's thread vs the tick thread, the entry's TargetWorld id vs the arrived world id, the
  `Allowed` reasons met while waiting, the destination icon.
Verdict: FAIL if C fails or any judged check is False; INVALID if a phase's host travel never ran (the rig: that phase is
not judged); else PASS.

**Amendment 1 (before run 2).** Run 1 FAIL on K2 alone: the regroup travelled the guest to the host's last destination
(arrived 19 s after the press, every other check True), but at sea the host's Jackdaw had sailed ~300 m off that point
on its own in the 90 s before. A fast travel lands at the destination, not at the partner. Changes: (code) a regroup's
cross-world travel ends with the regroup's own press once the partner's body is here and 3 s have passed (on foot: beside
it; at the wheel: beside its ghost with PeerShip, else the regroup's own refusal); (rig) the phases run **F, K, B**: K on
land (the guest's follow set to 1 at sea, the host travels sea -> Havana, the guest regroups to Havana), B Havana -> sea
followed (the guest's follow set back to 2). Checks, bars and the verdict rule are unchanged.

"The partner is still where its last fast travel took it" (GoToPartner, the notice, the icon) is: its pose's world is the
entry's TargetWorld id, or the first other world its poses named after the travel arrived (`[Travel] peer N arrived ...`
logs whether the two ids are equal), so K does not depend on the UNVERIFIED id equality.
