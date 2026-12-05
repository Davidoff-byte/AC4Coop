# Walking on the partner's ship (2026-12-01)

Goal: a player boards the partner's ghost Jackdaw (`sync/peership`, `[Coop] PeerShip`), stays on its deck while it
sails (carried with it), and leaves it again. Key: `[Coop] WalkPartnerShip` (default 0).

Static RE on `AC4BFSP.exe` (IDA 9.3, `D:\AC4-RE\ida\AC4BFSP.exe.i64`, imagebase 0x400000). Every VA below was read in
that database this session (decompile + disasm); nothing here was observed live before the scenario runs below. Struct
offsets marked (hdr) come from the compiler (`offsetof` on `v2/engine/scimitar/...`, MSVC 14.44, x86), not from a hand
count.

## 1. How the engine keeps a player on a moving ship

It is **not** body velocity and it is **not** an entity parent. It is the *physics hierarchy*: the player's
CharacterController becomes a hierarchy child of the ship component it stands on, and every move of that father pushes
the father's own motion into the child.

| step | VA | what it does (quoted reading) |
|---|---|---|
| a | `sub_1D45570` (HumanGround) | calls `sub_16EC570(1)`, then `v = sub_73EDC0(CC)`; if `v` changed: `s = sub_16DA550(29, 1)` and `s ? Human::SetOnShip(s) (sub_16B04F0) : clear after 1.5 s (sub_16A12F0)` |
| b | `sub_16EC570` -> `sub_16DE6A0(human, 4, 1)` | `CC = sub_5FC130(human+0x108)`; walks the CC's contact list at `CC+0x18` (64-byte entries, `sub_625DE0`) for the first entry with `flags(+0x28) & 4`; that entry's component `+0x2C` (dropped unless the handle at `+0x34` resolves to an object whose `+0xCC == +0x30`) becomes the CC's father through `sub_7437A0` unless `sub_4F9990(comp)` (an IsKindOf) refuses it. With `force = 1` and no such contact the father is cleared. |
| c | `sub_7437A0(child, father)` = PhysicComponent::SetHierarchyFather | handle at `child+0x2C` (hdr: PhysicComponent `m_HierarchyFatherHandle`); old father `vt[+0x130](old, child)` (remove), new father `vt[+0x12C](new, child)` (add) |
| d | `0x74DAA0` (vt +0x12C, shared by ShipPhysicComponent `0x272D378` and CharacterController `0x1E6EE10`) = AddChild | creates the father's PhysicHierarchy at `father+0x24` (128 B, ctor `sub_74B300`): `+0x30..+0x6F` = a snapshot of the father's owner entity matrix (`owner+0x10`, or `sub_6BC3A0(owner+8)` when the owner has an entity father), children at `+0x70` (u16 count `+0x76`, `sub_743630`) |
| e | `sub_74F750(father)` (thiscall, `retn`, 0x48 B) = hierarchy update | new = the owner's matrix (as in d); `sub_74EF20(father+0x24, &new)`; snapshot = new |
| f | `sub_74EF20` | under lock `dword_2AC29B8` copies the child list; rotation delta (axis-angle -> quaternion) between snapshot and new, and per child the displacement of the child's own position carried by the father's motion; calls `child->vt[+0x134](&displacement, &rotation)` |
| g | CharacterController vt `+0x134` = `0x7B34C0` | unless `CC+0x530` (hdr: `m_PauseHierarchyChanges`): `CC+0xB0 += displacement` (hdr: `m_ExtraDisplacement`), and the rotation is applied to `CC+0x510` (hdr: `m_ShapePhantom`) via `sub_BABAB0` |
| h | `sub_7C97F0` (CC) | `CC+0xA0 (m_Velocity) += CC+0xB0 * (1/dt)` (`world+0x8A4`): the carried displacement becomes this frame's velocity |

Who calls step e:
- `sub_1C80420` = **ShipPhysicComponent vtable slot 47** (`0x272D434`). `Entity::SetGlobalMatrixInternal` (`0x528200`,
  `updatePhysics = 1`) calls slot 47 on each of the entity's PhysicComponents (`entity-child-list.md`). Slot 47 runs the
  RigidBodyComponent slot 47 `sub_73F150` (a keyframed body, motion type 4, gets `sub_C982D0` hard keyframe; else
  `sub_5B4070` sets the transform), then `sub_74F750(this)` if `this+0x24`, then for every hull element
  (`this+0x370`, stride 0x60, u16 count `+0x376`) whose component has `+0x24`, `sub_74F750(element)` (only when
  `sub_468830(ship)`, an IsKindOf on the entity), then `sub_1C51AD0`.
- `sub_74F7A0` = a RigidBodyComponent's post-simulation update: `sub_74F750(this)` when `+0x24` and `+0x12B`.
- `sub_7CB840` (CharacterController vt slot 84).

The support ship: `sub_73EDC0(CC)` = `*(father+8)` (the father component's owner entity); `sub_16DA550` climbs it with
`sub_51D580` (parents at `entity+0x58` while IsKindOf `off_275E670`) and accepts kind `((entity+0x9C) >> 3) & 0x3F == 29`
(the ship kind; `engine/ship` reads the same word: `(f & 0x1F8) == 0xE8`).

Entity-level fathering (`sub_63C470` = Entity::SetFather, queued through `sub_5A5B40`) is a separate mechanism: the
wheel state `sub_1B51AB0` and the ship-deck FSM (`sub_13EEF10` enter / `sub_13EEF90` exit) use it. Walking the deck
does not need it (step a-h are enough); not used here.

## 2. Consequences for the ghost

- The ghost is written with `Entity::SetGlobalMatrixInternal(m, physics = 1)` on both of its write paths
  (`sync/peership` Drive, `sync/avatar` deck path), and its ShipPhysicComponent has `m_DriveEntity` off. Slot 47 above
  is therefore called on every write: **the engine's own carry path already runs for the ghost.** Whether a player is
  actually carried depends only on step b: does the local CharacterController adopt a ghost component as its father?
- So the parent session's premise ("kinematic writes, missing platform velocity") is not what decides it (static
  reading; the live answer is S-board-ghost below). Giving the ghost body velocities would change nothing in steps a-h.
- Hazards found on the way (static):
  1. The engine sets the rider's Human `m_IsOnShipEntity` (hdr `+0xB30`; `m_IsOnShip +0xB2C`) to the **ghost** (step a).
     `engine::ship::PlayerShip()` / `AboardShip()` read that field, and twelve v2 call sites treat the answer as *our own
     Jackdaw* (`sync/peership` would stream the partner's ghost as our ship). This is a bug today too, for a player who
     swims onto a ghost with the key off.
  2. The deck path writes the ghost from the partner body's update, on another thread (`sync/avatar`, "may be writing
     right now on another thread"); with a rider, `sub_74EF20` would call the rider's CC `vt[+0x134]` from that thread.

## 3. Design (`[Coop] WalkPartnerShip=1`)

- **Riding** = the local CC's father (`CC+0x2C`) is a component whose owner entity, or one of its parents along
  `+0x58` (at most 4), is a partner ghost. Pure reads; computed each frame on the local player's tick.
- **Own ship stays ours.** `engine::ship::PlayerShip()` and `AboardShip()` skip a registered partner ghost
  (`m_IsOnShipEntity`, then `m_Data.m_Vehicle`, then the last own Jackdaw seen). peership registers its ghosts.
- **One writer while riding.** peership's deck path (the partner body's update) does not write a ghost we ride; this
  tick writes it, the body follows (the existing fallback path).
- **Hierarchy kick.** After this tick writes a ghost we ride, `sub_74F750(father)` runs once more on our father. It is the
  engine's own update and is idempotent: if slot 47 already moved the snapshot (native path), the delta is zero. The
  probe counts which case happened (snapshot translation before the kick == the owner's matrix -> native; else kick).
- **Probe.** Every 0.5 s within 60 m of a ghost: the father chain, `m_IsOnShipEntity`, our position in the ghost's
  frame, the ghost's speed (log `[WalkShip] pos`); counters every 5 s (`[Stats] walkship`).
- **DevTools pilot**: `teleport --board dx dy dz` = our position in our own ship's frame plus (dx, dy, dz), mapped onto
  the partner ghost's frame (the same Jackdaw model); `teleport --ghost x y z` = a point in the ghost's frame.

Not in scope (follow-ups): the partner's view of a rider (the host draws the guest's body from its world stream, so it
lags the host's real deck by the ghost delay; a reverse deck pose is needed), taking the ghost's wheel, boarding combat.

## 4. Oracle: S-board-ghost (pre-registered in `tools/scenarios/S-board-ghost.ps1` before its first run)

See the scenario header. PASS needs: both at sea; the guest boarded (on the deck 3-5 s after the board command); held
within 2.0 m of its deck spot in the ghost's frame on every sample for 60 s while the ghost moved >= 100 m; left again
(teleported into the sea beside the hull: riding ends within 5 s and the ghost sails >= 10 m away from it in 10 s); no
crash context; S-link PASS.
