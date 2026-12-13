# Dead guards standing on the guest: what re-asserts the idle, and ReplicaDieHold (2026-12-13)

Static only. IDA 9.3, `D:\AC4-RE\ida\AC4BFSP.exe.i64` (SP 1.08 exe md5 2058342866688f78) and
`D:\AC4-RE\ida\AC4BFMP.exe.i64`. Nothing renamed or saved in either idb. Code: branch `fix/dead-guards` off
`rewrite/v2` 88e0c70. Follows `docs/v2/re/replica-death-idle.md` (leads of 2026-12-12).

## Symptom (live 2026-12-12 s6, ini ReplicaDie=2, ReplicaDieOwnAction=1)
3 corpses held, 1 down at ratio 0.68, 3 stood idle: 255-280 replays of the death action, the idle 0x5BE5AA3E current
again ~60 ms after each replay, timeout at 10 s. The 80 % replay tweak (f1f1caf) made it worse and was reverted (7a1af11).

## Current guest approach (ReplicaDie=2, `sync/owned.cpp` OwnUpdate, life 1 -> 6 -> 3)
1. Owner's death report -> life 1. On the body's own update: `npc::Kill(ent, false)` (SetLife -1, dead flags, AI +0x8C,
   collision off, no clip), `npc::Take` (BhvGenericNPC component disabled, CharacterController m_DriveEntity = 0).
2. life 6: keep copying the owner's stream; the alias at the death report (or the next stable one) is the death action;
   replay it whenever the body's current action is something else; freeze (time scale 0) once it is current and >= 75 %.
3. life 3: corpse, stays taken.

## F1. Take does not stop the body's own action requests (V)
- `npc::Take` disables only the BhvGenericNPC component (`Component::SetEnabled(false)`) and clears m_DriveEntity.
- The Human update `sub_16FA7D0` (our OwnUpdate is called from inside it, at 0x016FAACD) runs every frame on that body
  regardless: it calls the Human's per-frame sub-updates `sub_16BC160`, `sub_16F6620`, `sub_16CE2F0`, the action
  sequence object at Human+0x818 (class vt 0x026BCD70, built in `sub_16CB480` 0x016CB6D0 by ctor `sub_13D96E0`; its
  vt[10] `sub_13D1760` issues `sub_6625D0(..., 0xFFFF, 3)` itself), etc. None of these is gated on BhvGenericNPC.
- The idle 0x5BE5AA3E is requested from 4 SP sites (byte search `3E AA E5 5B`: 0x00FC56B8 picker `sub_FC5620`,
  0x00FE9632 locomotion `sub_FE9220`, 0x01C5FD99, 0x01C6B01F `sub_1C6B000`); the picker result is requested by
  `sub_FFA620` (ground locomotion state OnEnter, via `sub_1D01A70`, a case of the 643-case state-enter dispatcher
  `sub_1D5E6E0`), `sub_FFA470`, `sub_FF92B0`, `sub_FE9220`. All request through `SetTargetAction 0x006625D0` (sub_13B5C30 / sub_13D1760 decompiled
  today; sub_FFA620 / sub_1C6B000 per replica-death-idle.md): `sub_6625D0(ac, alias, ..., 0xFFFF, 3)`.
- So the root cause: after Take, the body is still a live Ground-context actor; its chart keeps choosing stand/idle and
  requesting it; our replay and its idle alternate (the 60 ms flap in s6). Verdict **CONFIRMED (mechanism), static**;
  which of the 4 sites fires on the s6 bodies is UNVERIFIED (runtime-only).

## F2. The engine's own way to stop it: the Dead context (V, with prior work)
- Native death switch: `Human::QueryInterface(99)` 0x0169A120 -> `CanDie` 0x01D281B0 -> `Die` 0x01D7A930 (vt slots at
  0x026E7D24 / 0x026E7D28) -> `sub_1D6FBA0`: with the Ground chart's current state kind 2 it fires transition 14 and
  sets the context switch callback `sub_1B256F0`, which takes context 19 (`sub_52C360(actor, 19)`) and switches the
  actor to it (`sub_13949F0` / `sub_1394A10`, writes the controller's state word). Dead state 3 `sub_13B5C30` plays its
  OWN death action (`sub_13A05F0`) on layer 3, optionally ragdolls, posts event 93. The Dead chart has no exit.
- That is what ReplicaDie=1 calls; play54 gave T-poses (5/5 Die ok) and the death animation is the engine's choice, not
  the owner's relayed one. Not used here. (Why T-pose: UNVERIFIED; Kill had already turned collision off before Die.)

## F3. The request funnel (V) — the minimal seam
- `sub_6625D0` = `thiscall(ac, alias, flags, params, channel, layer)`, retn 14h: `[ecx+8] != dword_2AC1408` -> `sub_65DCB0`.
- `sub_65DCB0` 0x0065DCB0: `thiscall(ac, alias, flags, params, channel, layer, a7)`, retn 18h (0x0065DDB2); alias remap
  `sub_501060` unless flags & 0x40000, resolve `sub_489970` / `sub_48EEC0`, then `sub_658CA0`. Returns 0 when the alias
  does not resolve. Prologue `55 8B EC 83 EC 0C` (position-independent). Callers (xrefs, complete): 0x00662210, 0x006623B0,
  0x006625D0, 0x00666B30, 0x006B0090.
- `sub_658CA0` (the request body) has 2 callers: `sub_65DCB0` and `sub_65DC80` 0x0065DC80 (`thiscall(ac, action, flags,
  params, channel, layer)` -> `sub_658CA0(..., 0)`, retn 14h, prologue `55 8B EC 8B 45 18`; caller `sub_1419AC0`, a
  method in vtables 0x026BFFA4 / 0x026D622C). Alias of an action object = `*(action + 8)` (as `npc::AliasOf`).
- `sub_6B0090` (sets the target) is also reached from `sub_648BD0` (callers `sub_658CA0`, `sub_669220`) and `sub_669220`
  directly; `sub_669220`'s only caller is `sub_6695F0`, referenced as data from `sub_5863D0` (a binding table).
  **Not covered** by the hook: that binding path. Covered: every code path into `sub_658CA0`.
- Our own code reaches the engine only through `ActionComponent::SetTargetAction` (v2/engine/scimitar/Components/
  ActionComponent.cpp; grep of v2 for 0x0065DCB0 / 0x0065DC80 / 0x00662210 / 0x006623B0 / 0x00666B30 / 0x006B0090 /
  0x00669220 / 0x00648BD0: 0 other hits).
- Byte uniqueness (SP): `55 8B EC 83 EC 0C 53 8B 5D 08 56 8B F1 8B 4E 18` -> 1 hit 0x0065DCB0; `55 8B EC 8B 41 08 3B 05`
  -> 1 hit 0x006625D0.

## MP (rule 4)
- AC4BFMP.exe: the funnel byte patterns above -> 0 hits; idle alias `3E AA E5 5B` -> 1 hit (0x00781E09, `push 5BE5AA3Eh`
  in a chunked function, call `sub_C6E0E3`). MP is laid out differently (split chunks); the fix patches AC4BFSP.exe
  only, which is the binary the mod runs in. No claim here about MP behaviour. METHOD byte search / COVERED whole MP
  image / NAMES none.

## Fix: [Coop] ReplicaDieHold (default 0, needs ReplicaDie=2)
- `engine/deadhold.h`: lock-free table (64 slots) of held ActionComponents with (entity, handle).
- `engine/npc.cpp`: hooks 0x0065DCB0 and 0x0065DC80 (HookManager, init thread). A request on a held ac that did not come
  through our wrapper (`g_ourActionCall`, thread-local, ++/-- around our SetTargetAction) is refused: return 0 (the
  engine's own "alias not resolved" result). A held slot whose handle no longer names its entity (`npc::StillIs`) is
  dropped and the request passes (freed body, reused address).
- `sync/owned.cpp`: at life 1 -> 6 (after Kill + Take) `npc::HoldDead`; slot dropped on Reset / Attach. Log lines
  `[Own] replica dead hold <id> body <p>: on`, the corpse line gains `hold on blocked <n> last <alias>`, and
  `[Stats] deadhold holds= blocked= stale= full=`.
- Nothing else in the ReplicaDie=2 logic changed: with the idle refused the existing replay/freeze path reaches 75 %.

## Tests
`tests/test_deadhold.cpp` (6 tests: empty pass, block engine / pass ours / pass other bodies, stale drop + reuse, slot
fields seen by the validity check, full + remove, concurrent Decide vs Add/Remove). Mutation (drop the `ours` rule):
3 checks fail. Suite: 129 tests, 0 failed. Synthetic: proves the rule, not that AC4 routes the s6 idle through it.

## Open / UNVERIFIED
- Runtime: that the s6 idle reached the body through 0x0065DCB0 / 0x0065DC80 (and not the 0x006695F0 binding or an
  action-graph transition that never makes a request). The live test below decides it (`blocked` > 0 and 0 timeouts).
- That `Human::GetActionComponent` (0x005FC110) is the same object the engine sites pass as ecx: sub_13B5C30 gets it
  through `sub_5FC110(Human+0x108)` (V); sub_13D1760 through `sub_1BFE890` (not read).
