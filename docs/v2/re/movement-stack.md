# Movement and locomotion stack (phase 2, static RE, started 2026-12-13)

Movement SDK track, phase 2. Binary `AC4BFSP.exe` 1.08 unless marked. Tags: [V] read in IDA in this track; [P] from
another note or thread, not re-read here; [U] unverified.

## 0. Leads already in hand (to verify before use)

Input seam (`bf-coop/ops/evidence/pilot/intention-seam.md`) [P]:
- IHumanGround vtable `0x026E7DC0`: slot 0 SetDirection `0x01CB91B0` (HumanGroundData+0x20), slot 1 SetSpeedRatio
  `0x01D51690` (+0x98). PadInput at AssassinTaskScope+0x120. The virtual-pad route is closed (one pad merge in SP).
- X360 MP PDB slot names for IHumanGround 0-233 (`ops/evidence/x360-mp-2014-pdb.md`). Match by method name, not slot.

MP replication model from the X360 PDB [P]: ground movement is replicated as a **steering target + speed** and
extrapolated on the duplicate (NetCharacter+0x220 SteeringData); in-air position and yaw are sent directly;
MoveReplicationMode FULL_MOVE 0 / STEERING_ALONE 1 / STEERING_BLENDED 2. State changes go as "transitions"
(NetCharacter+0x2F0 TransitionManager). This is the design the SDK copies: drive a remote character through its own
steering input, not by setting its matrix.

AI context / FSM (dead-guards thread, `docs/v2/evidence/dead-guards-2026-12-13.md` on fix/dead-guards 6fd7da7, Kamzik's
functions, credit Kamzik) [P]:
- `AIActor::EnterContext(id)` `0x0052DFF0`, `ExitCurrentContext()` `0x0052C330`, `GetCurrentContextID(track)`
  `0x0052C2E0`, `GetContextOnMainTrack` `0x0052C360` (thiscall(actor,id), retn 4; main track at actor+8+48*actor[0x100]).
- `Human::GetContextByID` `0x016F19E0` (vt[8] of the track owner; creates the context if missing). Human derives from
  AIActor. Context 19 = Dead, at Human+0x744 in HumanContextBundle.
- Death: Die -> `sub_1D6FBA0` (needs transition 14 in fsm+0x100) -> ExitCurrentContext -> Dead param -> Ground chart
  teardown -> EnterContext(19) via `sub_1D659D0(fsm, 663)`. Dead callback `sub_1B256F0`.
- Ground state 115 (dispatcher `sub_1D5E6E0`) requests idle `0x5BE5AA3E` on every entry. All action requests go through
  `0x0065DCB0` / `0x0065DC80`. MP: 0 pattern hits for these functions.

Frame jobs that touch locomotion (`entity-component-tick.md` §3) [V]: NavigationSteeringUpdate `sub_6221D0`,
NavigationPathingUpdate `sub_61F230`, AIWorldManagersStep1/2 `sub_1712270` / `sub_64A680`.

Current v2 puppet drive (the thing this replaces): `v2/engine/puppet_drive.cpp` sets the entity matrix each frame
(`SetGlobalMatrixInternal 0x00528200`), clears CharacterController m_DriveEntity, disables collision and copies
animation actions.

## 1. Findings so far

### 1a. The speed ratio is consumed by the HumanGround FSM [V] (closes intention-seam.md U3 for +0x98)

- `SetSpeedRatio` (slot 1, `0x01D51690`) lazily builds a 0xA80 FSM at IHumanGround+0x90 (`sub_1D22EC0`), whose scope
  (+0xC) is a 0x1E00 object (`sub_1D49ED0` -> ctor `sub_1D47180`); scope+8 = HumanGroundData. It writes data+0x98 and
  clears scope+0x5F8.
- `sub_1CECFC0(scope)` (17 callers in the HumanGround FSM range) reads data+0x98 (DestSpeedRatio), +0x125
  (DestMvtType) and +0xED (Sprint) and produces: scope+0x43C = speed `0.2*ratio (+0.6 run / +0.8 run+sprint / +0.2
  sprint)`, clamped to 1; scope+0x424 = gait (0 stop, 2 move, via `sub_197A390(mvtType, ratio)`); scope+0x42C = run
  flag; scope+0x440 = `sub_1CECDA0(speed)`. **When scope+0x5F8 is non-zero the data is ignored** and the gait comes
  from scope+0x43C alone, which is why `SetSpeedRatio` clears it: it is an override switch.
- `sub_1D40D80` (a state handler called from the dispatcher `sub_1D634D0`) leaves idle for the move state
  `sub_1D3D440` when data+0x98 > 0 (returns transition `569347`).

So writing DestSpeedRatio (slot 1) does reach locomotion for any Human with a HumanGround FSM. Direction: see §1a2.

### 1a2. The direction is consumed too, and the whole ground update chain [V]

Chain, top to bottom:

1. **HumanGround main vt `0x026E8AE8` slot 15 = `sub_1D80950(event)`** (only data xref `0x026E8B24`): builds the
   FSM lazily (same `sub_1D22EC0` as SetSpeedRatio) and calls `sub_1D65BB0(fsm, event)`.
2. `sub_1D65BB0` is the statechart step: for each active state id (u16 list fsm+0x118, count +0x11E) it asks
   `sub_1D634D0(state, event)` for a transition code. Code low 10 bits = target. **Target < 0x284 (644)** is an
   internal state: exit `sub_1D60EC0`, enter `sub_1D65960` + `sub_1D63440` (which runs the state dispatcher
   `sub_1D5E6E0`). **Target >= 644 leaves the context**: `sub_1D621D0`, then `AIActor::EnterContext(target - 644)`
   (`sub_52DFF0`). That matches the dead-guards note: `sub_1D659D0(fsm, 663)` = EnterContext(19) = Dead.
3. Inside `sub_1D634D0`:
   - `sub_1D40D80` leaves idle for the move state when DestSpeedRatio > 0 (§1a);
   - **`sub_1DF4960` is the locomotion update**: runs `sub_1CECFC0` (speed and gait from the data), then takes the
     signed angle between the body's forward (entity matrix row at +0x10) and **DestHeading (data+0x20)** -> state+0x48,
     gait -> state+0x70, and writes an animation input block at `*(state+0x168)`: +0x60 speed (scope+0x43C), +0x64 turn
     angle, +0x68, +0x6C gait, +0x70 a value from the entity's +0x5C component +0x8A0, +0x20..+0x50 the body matrix rows.
   - `sub_1CFBB80(scope)` (callers `sub_1D09210`, `sub_1D570F0`) computes the same signed turn angle into scope+0x448,
     0 when DestHeading is the zero vector.

So **direction and speed become a turn angle and a speed fed to the animation graph**: locomotion is animation-driven
(the body moves by the animation, [U] which root-motion consumer moves the entity). This is why setting the matrix
fights the game while setting DestHeading/DestSpeedRatio does not.

Getter used everywhere: `sub_1D54FD0(x)` = `(x+0xC)->+0xC` (FSM -> scope, built on demand), ~100+ callers.

### 1c. What drives a body that is not the player: measured, not static [P, v1 runs 2026-11-15]

Source: v1 `src/phase1.cpp:1951-1975, 2640-2684` and `src/puppet_stim.cpp:248-310` on this branch; evidence
`docs/evidence/native-replica-2026-11-15.md` and `docs/design/native-replica.md` (AC4Coop-combat3e line, solo-tested).

| Drive path tried on the co-op puppet | Run | Own movement |
|---|---|---|
| HumanGroundData +0x20/+0x98 field writes | 17580 | 0.0 m (49 of 63 ground windows) |
| The puppet's own IHumanGround slots 1/0 (FSM present at HumanGround+0xA0) | 19364 | 0.0 m |
| `CSrvNavigation::NavigateToPosition` (svc slot 49, `0x01793650`) | 26108, 25508, ... v9 28064 | 86-118 % of the peer path; v9 oracle 4/4, p95 0.60 m |

- A probe on SetSpeedRatio saw 256 of 256 calls from the player and none from ~50 NPCs. So NPCs do not use the
  IHumanGround slots; their locomotion comes from the navigation service.
- Service: `svc = *(*(entity+0xE8)+0x94)`, vt `0x026F4B70`. It must be started once (`sub_A011D0`, thiscall ecx=svc) when
  `u16 svc+0xA == 0 && svc+0x88 == 0`, and its location updated per frame (`sub_179CDF0`, slot 45).
- NavigateToPosition is thiscall with 12 args, `retn 30h`: (Vec4* pos, NavigationSpeed, bool, bool, float, bool, Vec4* dir,
  Entity*, float, NavigationContextID, float, float). The template comes from the engine caller `0x01282FD0`:
  `(pos, 4, 0, 1, 0.5f, 0, &dir, nullptr, 0.985f, -1, 4.5f, 1.0f)`. NavigationSpeed: 1 Stop, 2 Slowest, 3 Slow,
  4 Regular, 5 RegularFast, 6 Fast, 7 VeryFast, 8 Fastest.
- Crash guards, both measured: skip the call while `[[svc+0x84]+0xC]+0xC8` is null (run 7432), or while
  `[[svc+0x84]+4]+0x40` is null (run 33576).
- Correction: a snap above 3 m, plus a blend toward the peer capped at 150 cm/s (400 at run starts). This is AC4 MP's
  STEERING_BLENDED.

Reconciling with §1a/§1a2 (static): the chart does read DestHeading and DestSpeedRatio. Why writes to them did not move
the puppet is [U]. Leading reading, not tested: an NPC's chart takes its move order from the nav service, so our values
are ignored or overwritten. Static check left open: writers of HumanGroundData+0x98 found outside slot 1 by encoding
family (`movss [r+98h]` 139 SP hits, `fstp` 67, `mov r32` 661, `mov imm` 132; the 23 in the HumanGround range that were
read are resets or state constants: `sub_1D2ECA0`, `sub_1D438B0` = 0, `sub_1CE0EC0` = 1.0, `sub_1DF5FE0` heading copy).

**SDK consequence:** remote humans are driven through the nav service (measured). The IHumanGround seam drives only a
body whose own controller calls it (the local player, measured by the Pilot, `docs/evidence/pilot-intent-2026-11-15.md`).

### 1b. Job edge direction (from entity-component-tick T1) [V, partial]

Node vt `0x01E50B20` / `0x01E50D84` slot 1 = `sub_A10280` -> `sub_A0B7A0(node+0x18, other)`: appends `other` to the
node's list (+0x20, count u16 +0x26) under the node lock. The first edge is from the node named BeginUpdateAINode,
which reads as "this node, then `other`" (naming only, [U]).

## 2. Plan for this phase

| Step | Question | Method |
|---|---|---|
| M1 | Who reads HumanGroundData+0x20/+0x98 each frame, and in which job | xrefs to the two fields' writers' struct; the Ground FSM update |
| M2 | How NPC steering reaches the body | answered by measurement (§1c): NPCs use the nav service, not IHumanGround. Open [U]: the nav-to-chart link inside the engine. Note: `sub_6221D0` at node+0xD4 is a release/swap routine (calls this+0x18 vt+100/+76, returns it to pool `dword_2AC40F0`), not the steering body; the job's delegates at +0x90/+0xA0 are `sub_6632C0`/`sub_70E800` (both `sub_54F3B0`) |
| M3 | What turns direction+speed into motion: anim-driven root motion vs CharacterController velocity | follow the Ground state update to BipedComponent / CharacterController |
| M4 | Context switches a remote needs (ground, air, climb, fight, dead) and their entry calls | AIActor context API above, per context id |
| M5 | MP: the same functions in `AC4BFMP.exe` | strings and job names, as in the spawner doc |

## 3. Phase 3: the SDK module (built, not run in game)

`v2/engine/movesdk.{h,cpp}` with the entry table `movesdk_sigs.h` and the matcher `sigscan.h`.

| API | Engine entry | Basis |
|---|---|---|
| `NavService(entity)` | `*(*(entity+0xE8)+0x94)`, vt `0x026F4B70` | v1 runs (§1c) |
| `NavStart(svc)` | `0x00A011D0` when u16 +0xA == 0 and +0x88 == 0 | v1 PuppetNavService, v2 `NavTick` |
| `NavLocate(svc)` | slot 45 `0x0179CDF0`, guard [[[svc+0x84]+4]+0x40] | v1 run 33576 |
| `NavigateTo(svc, pos, Speed, dir)` | slot 49 `0x01793650`, retn 30h, both guards | v1 runs 26108..28064 |
| `GroundInterface(human)` / `GroundIntent(ihg, dir, ratio)` | `*(Human+0x720)+0x10`, slots 1 then 0 | Pilot run (player only) |

- **Gate** (`Gate()`, init thread, after `tick::Install`): for each entry the IDA signature (operands wildcarded) must
  match at its VA, and the 4 marked unique must have exactly one hit in the executable sections; 4 vtable slots must
  hold their entries. Any failure turns the whole SDK off (`kNotReady`). The signatures verify; they do not relocate.
- **Offline oracle**: `py tools\movesdk_sigs_check.py` parses the same header and checks it against the reference exe.
  2026-12-13: VERDICT OK (5 entries, 4 slots). Negative control: one byte changed in NavStart's pattern plus a slot
  pointed at the wrong entry gives FAIL on exactly those 2 rows, rc 1.
- **Unit tests**: `test_sigscan.cpp` (parser, unique/ambiguous/end-of-buffer, every SDK pattern parses). 151 tests,
  0 failed.
- `puppet::NavTick` now calls the SDK (one place for these addresses, R7). The old inline code had the same start rule
  and guard.
- Not run in the game yet. The `[MoveSDK]` gate lines are the first thing to read in the next live log.

## 4. M5 first check: do the SDK signatures carry over to MP? [V, negative]

| Claim | METHOD | COVERED | NAMES |
|---|---|---|---|
| The 4 unique SDK signatures (NavigateToPosition, NavStart, NavLocate, SetSpeedRatio) do not occur in AC4BFMP.exe | byte scan of `movesdk_sigs.h` patterns (operands wildcarded) with `tools/movesdk_sigs_check.py`'s parser | every executable section of `AC4BFMP.exe` (the Steam install copy) | n/a |

Result: 0/0/0/0 hits. SetDirection's 8-byte stub has 1 hit at `0x00A5A354`, which proves nothing because the pattern is
not unique. This shows only that the SP signatures do not port as they are. It does **not** show that MP lacks the
functions: MP is a different compile, so the prologues and register allocation differ. Finding MP's NavigateToPosition
needs the PDB slot names (`ops/evidence/x360-mp-2014-pdb.md`) and the CSrvNavigation vtable in the MP idb. Open.
