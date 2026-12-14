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

## Addendum (same day): why the unattended control did not reproduce s6

Integrator runs on dbeed2a: `local/live-2026-12-13/dg-fix2` (ReplicaDieHold=1) 7/7 held, blocked 8; **control**
`local/live-2026-12-13/dg-ctl` (ReplicaDieHold=0) also 7/7 held, 0 replays, 0 timeouts. The rig does not reproduce s6,
so the fix arm proves nothing yet.

### Log diff (s6 host 12992 vs dg-ctl guest 28080)
| | s6 (host 12992, the guest's soldiers) | dg-ctl (guest 28080, the host's soldiers) |
|---|---|---|
| how killed | the guest in an on-foot fight, deaths 2-4 s apart (166.7, 169.2, 171.6, 173.5, 177.3, 180.8 s) | pilot lifehit, one calm guard every ~8 s |
| killer's puppet near the bodies | yes: `[Combat] near the puppet` lists the bodies at 0.5-3.0 m, 12-30 bodies within 12 m | no `near the puppet` line at all (0) |
| death actions | 6C64xxxx family (6C64021C, 6C6401F7, 6C64016E, 6C640162, 6C64015C, 6C6401F8), one 8E70D198 (hit reaction) | 5265Axxx family (6 of 7), 123DFF9C, one 6C6401FA |
| outcome | 3 timeouts on the idle 5BE5AA3E (255 / 280 / 276 replays), 1 timeout at 0.68, 1 held after 119 replays | 7 held, 0 replays |

Aliases are action ids, not CRC names: `known.py 6C64021C` / `5265A01C` -> 0 hits in the 820k dictionary.

### Ground chart path per body (s6 host, `[Combat] near the puppet` lines, before and after its death)
| body | NetId | result | path before death | path after death |
|---|---|---|---|---|
| 4055D300 | 01000004 | timeout idle, 255 replays | 1/2/3/4/26/27 (165.95 s) | 1/2/3/115/0/0 (178.0, 184.0 s) |
| 407AB7E0 | 01000001 | timeout idle, 280 replays | 1/2/3/4/26/27 (178.0 s) | - |
| 3D802BF0 | 00000001 | timeout idle, 276 replays | 1/2/3/4/26/27 (75.6, 117.8 s) | 1/2/3/115/0/0 (190.1, 196.1 s) |
| 41168A60 | 01000005 | held after 119 replays | 1/2/3/4/26/27 (165.95 s) | - |
| 405A2220 | 01000002 | timeout on its death action at 0.68 | 1/2/3/4/5/6 (171.98 s) | 0/0/0/0/0/0 (184.0, 190.1, 196.1 s) |
| 40879C80 | 01000003 | held, 0 replays | 1/2/3/4/5/6 (171.98 s) | 1/2/3/115/0/0 (178.0 s) |
| 40693270 | 01000006 | held, 2 replays | - | 1/2/3/115/0/0 (171.98 s) |

All 3 idling bodies (and the 119-replay one) were in 4/26/27 before death; the two in 4/5/6 never idled. n is small
(4 vs 2): the pre-state is a lead, labelled UNVERIFIED as the cause.

### What state 115 is (V, IDA SP)
The state-enter dispatcher `sub_1D5E6E0` (643-case switch on the state id, jump table 0x01D604A8): case 115 = entry
0x01D604A8 + 114*4 = 0x01D60670 -> 0x01D5EC31, the only xref to `sub_1D01A70`, which calls `sub_FFA620` (ground
locomotion OnEnter) -> `SetTargetAction(sub_FC5620() = 0x5BE5AA3E, ..., 0xFFFF, 3)`. So the idle on the s6 corpses is
the Ground chart entering state 115; each entry requests the idle once. Our replay ends the current action, the chart
re-enters 115, the idle is requested again: the 60 ms flap. Body 405A2220, whose chart path went to 0/0/0/0/0/0, never
showed the idle (it stopped at 0.68 on its own death action).

### Rig change
kill_rig / kills_own_rig kill calm guards (no fight, nobody near): their charts never reach 4/26/27 -> 115. New
`tools/scenarios/S-deadguards.ps1` + `deadguard_rig.ps1` + `tools/deadguard_judge.py` (self-test passes): the guest goes
to notoriety max with the host 4 m away, then kills its nearest engaged fighter (paired with a host body within 1 m;
provoked with lifehit 5 first when > 6 m away) 8 times, 3 s apart; judged on the host log. The death and corpse lines
now carry the body's Ground path (`path a/b/c/d/e/f`), so V (>= 3 deaths from 4/26/27) is checked, not assumed.
UNVERIFIED that notoriety max + lifehit produces the s6 pre-state; V says so per run (INVALID when it does not).

### Rig v2 result and rig v3 (same day)
- S-deadguards on c7a162e (rig v2): both arms INVALID as judged then (host log only: 4 deaths, 0 from 4/26/27). Re-judged
  on BOTH copies (`deadguard_judge.py <guest log> 0 <host log> 0`, dg2-hold0): deaths 8, from 4/26/27 2, held 7, timeout 1
  (on its own death action 00000032, not the idle), max replays 1. Cause of "4 of 8": every kill landed; a replica death
  is logged on the copy that did NOT own the soldier, and ownership split 4/4 (guest lifehit "after -1" = its own
  soldier, the replica died on the host; "after 45" = a replica here, the host killed it, the replica died on the guest).
- Pad lookup: one "Local\ac4pilot-pad-15332 not found" while the guest's log shows the pad section made at 0.547 s
  ([Pilot] on: pad section 07690000) and [Pilot] Enabled=1: not the ini. The step it hit is unknown (the hold 0 rig log
  was overwritten by hold 1: same %TEMP% name). v3: one rig log per arm, and a pilot call that cannot open the section
  is retried 3x 2 s apart and logged ("pilot retry").
- Judge amended before v3's first run: both copies, ids tagged per copy (self-test covers it).
- Rig v3 per kill: guest 2.5 m from the target, native fight trigger (stim 257) + engagement hit (lifehit 5), wait up
  to 15 s for the host body's Ground path 4/26/27 in the host's `[Combat] near the puppet` lines, kill either way, print
  "path wait ok|timeout". Not `fi enter/attack` (a Guards=1 sync intent, not the engine's fight).

## Addendum 4 — AI contexts (Kamzik's AC4BFCommunityPatches), ReplicaDieContext (2026-12-13, static)

Source: Kamzik's **AC4BFCommunityPatches** (https://github.com/Kamzik123/AC4BFCommunityPatches; krys has permission to
use it), read through the GitHub API, nothing run. `sdk/AC4/Scimitar/Entity/AI/AIActor.cpp` / `Human.cpp` / `.h`:

| Kamzik name | address | IDA SP 1.08 (AC4BFSP.exe.i64, read 2026-12-13) |
|---|---|---|
| `AIActor::EnterContext(int id)` | 0x0052DFF0 | thiscall, `retn 4`. track = actor+8+48*`*(u8*)(actor+0x100)`; ctx = owner vt[8](trackId, id); track+0x14 = ctx; track+0 = 1; ctx vt[12] (Enter). Bytes `0F B6 81 00 01 00 00 8D 04 40 03 C0 56 8D 74 C1 08 8B 45 08 8B 4E 28`: 1 hit |
| `AIActor::ExitCurrentContext()` | 0x0052C330 | thiscall; current ctx vt[14] (Exit); track+0x10 = its id. Bytes (25): 1 hit |
| `AIActor::GetCurrentContextID(track)` | 0x0052C2E0 | thiscall, `retn 4`; 2 when no current context |
| `Human::GetContextByID(track, id)` | 0x016F19E0 | id 19 -> `sub_16E6780(Human+0x744)` = `HumanContextBundle::m_Dead` (bundle base Human+0x720 = m_Ground, index 9) |
| `class Human : public AIActor` | — | so the actor pointer is the Human; `m_ActorMainTrack` at +0x100 matches `this+256` in the decompile |

The engine's own death uses exactly these (no other route needed): `Die` 0x01D7A930 -> `sub_1D6FBA0` (Ground chart, path
kind 2, transition 14 in the current state's list fsm+0x100, `sub_15DFE50`), then at 0x01D6FC72: `sub_59AA90(fsm+0xE0)`,
**ExitCurrentContext**, callback `sub_1B256F0` (gets context 19 with `sub_52C360`, writes the Dead chart's entry parameter:
slot = `*(dfsm+0x64)`, slot[0] = -11 then **1**, slot[2] = nullsub_26 0x01426100, slot[1] = a3), then
`sub_1D659D0(fsm, 663)` = Ground teardown `sub_1D621D0` + **EnterContext(663 - 644 = 19)** (disasm 0x01D659F6..0x01D65A0C).

Dead context (vt 0x026E92A0): Enter vt[12] 0x013CF450 -> `sub_13CAB80(1)`; Exit vt[14] 0x013CF4E0; update vt[15]
0x013CF470 -> `sub_13CD620`. Dead chart (`sub_13CAB80`, stable states from `byte_293F744` = 0x06: 2 and 3):

- state 1 `sub_13B5B60` -> `sub_1394A50`: parameter **1** -> state **3**; parameter **0** -> state **2**; anything else ->
  next state 0 (out-of-table read: never call Enter without the parameter written).
- state 3 `sub_13B5C30` (ReplicaDie=1, play54 T-pose): its own death action (`sub_13A05F0`) through SetTargetAction on
  layer 3, Human+0x110 vt[0](2), ragdoll `sub_573010` when slot[1] != 0 (Die passes 0), event 93; per frame `sub_572F80`.
- state 2: only `*(sub_52B180(...)+157) = 0` (and, from state 1, Human+0x110 vt[0](0) when its vt[5] is false); **no
  action request, no per-frame work** (`sub_13CD620` handles states 1 and 3 only).

**Answer to the brief.** Yes: the guest can use Kamzik's enter/exit to put the replica into the real Dead context, and
the engine's own sequence is the safe way to call them (Exit, parameter, Ground teardown, Enter). With parameter **0**
the body lands in Dead state 2: the Ground chart (state 115, the 60 ms idle re-request) is torn down and nothing in the
Dead context requests an action, so the owner's relayed death action (ours, ReplicaDie=2) is the last request standing.

**play54 T-pose.** ReplicaDie=1 ran the identical switch with parameter 1 (state 3). The only differences of the new mode
are the parameter (state 2 instead of 3: no own death action, no Human+0x110 mode 2, no event 93, no per-frame
`sub_572F80`) and that the owner's death action is replayed on top. The T-pose cause is **UNVERIFIED**: if it came from
state 3's work (e.g. `sub_572F80` on a body Kill left without collision), the new mode avoids it; if it came from the
Ground exit / teardown itself, it does not. The S-deadguards ctx arm separates the two (capture check).

**MP (rule 4).** AC4BFMP.exe.i64: EnterContext / ExitCurrentContext byte patterns (with the +0x100 / +8 displacements
wildcarded): 0 hits; `"HumanActorContext"` string present (0x013CF850). METHOD find_bytes / COVERED whole image /
NAMES none. The mod patches SP only; MP has the context system under another layout. [UNPROVEN that MP has no such call.]

**Implementation** (branch fix/dead-guards): `[Coop] ReplicaDieContext` (default 0), needs ReplicaDie=2, combinable
with ReplicaDieHold. `engine/deadctx.h` (pure preconditions, tests/test_deadctx.cpp, 4 tests; mutation: dropping the
transition-14 check fails 1), `engine/npc DeadContext` (reads, stage-1 checks, GetContextByID(19), stage-2 slot check,
then the engine's sequence with parameter 0; result = GetCurrentContextID(mainTrack) == 19). Nothing is changed when a
check refuses (rc < 0). Log: `[Own] replica dead context <id> body <p>: rc N (...)`, corpse line `... ctx N`,
`[Stats] deadctx entered= notdead= refused=`. Judge: `ctx=` arm and `CTXFIXED` (pre-registered above, before any run).

## Addendum 5 — rc -5 root cause and fix (2026-12-14, static; live pending)

Live on 6fd7da7 (`local/live-2026-12-13/dg-ctx`, `dg-ctx-hold1`): every Ground body refused with rc -5 (no Die
transition), 10 of 10 (6 + 4); the others rc -2 (path 0/0/0/0/0/0); deadctx entered=0.

**Root cause (V, IDA SP 1.08).** fsm+0x100 is not the state's static transition list: it is the chart's
*requested-transition set*, a SmallArray at fsm+0xE0+0x20. `sub_59C660(fsm+0xE0, id)` appends (bytes at 0x0059C660:
Contains, grow, append), `sub_59AA90(fsm+0xE0)` empties it. CanDie 0x01D281B0 -> `sub_1D03E50(fsm, a2)` is what
requests 14: path kind 2, state (path+6) != 135 -> 0x01D03EB1 `push 0Eh; lea ecx,[edi+0E0h]; call sub_59C660`, answer 2;
state 135 asks `sub_1699A20` and may request 350 (-> `sub_1CD1900`) instead. Die `sub_1D6FBA0` only consumes it. The
engine always asks CanDie before Die; ReplicaDie=1 (`npc::Die`) did too (play54: 5/5). DeadContext never called CanDie,
so the set was empty on every body. The fsm pointer was right: HumanGround vt[8] `0x01CB8EB0` maps id 99 to this+0x28, and
Die / CanDie use iface+0x78 = HG+0xA0, the pointer DeadContext reads. Not lazy population, not Take, not timing.

**Fix** (`engine/npc DeadContext`, `engine/deadctx.h`): stage 1 adds the state (path+6) and refuses 135 (rc -9, fight
state: CanDie there may request 350, whose callback is not the Dead entry); stage 2 unchanged; stage 3 calls CanDie on
the Die interface (QueryInterface 99, must equal HG+0x28; rc -10 when it answers false), then Die's own check of 14
(rc -5 now means CanDie ran and 14 is still missing). Then the engine sequence, whose `sub_59AA90` clears our 14.
The death log line now carries the main track's context id (`ctx N`) so the rc -2 bodies' context is known next run.
Units: 0x0169A120, 0x01D281B0, 0x015DFE50 already in `decomp/units.json` (015DFE50 text corrected). Tests: 153, 0 failed
(`deadctx_requested` new). spine_gate VERDICT OK. MP: not re-checked for CanDie (the mod patches SP only) [UNPROVEN].

**Rig v4** (`deadguard_rig.ps1`): the control arm's stim 257 + lifehit 5 brought the target to 4/26/27 on 1 of 8 kills
(5 of 8 and 3 of 8 in the ctx arms; the misses were 0/0/0/0/0/0 = not in Ground, or not among the host's 4 logged
bodies). Now, after 2 s of waiting, the rig takes any body the host's newest `near the puppet` line shows at 4/26 that has
a live pair on the guest within 1 m (logged "swapped to a body already at 4/26"), and keeps killing (cap 12) until 8 kills
and 4 path-ok. The judge is unchanged.
