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

So writing DestSpeedRatio (slot 1) does reach locomotion for any Human with a HumanGround FSM. Direction (+0x20)
consumer: not yet found (29 `movaps xmm,[r+20h]` sites in 0x1CE0000-0x1D80000 are the candidates; two read so far are
unrelated).

### 1b. Job edge direction (from entity-component-tick T1) [V, partial]

Node vt `0x01E50B20` / `0x01E50D84` slot 1 = `sub_A10280` -> `sub_A0B7A0(node+0x18, other)`: appends `other` to the
node's list (+0x20, count u16 +0x26) under the node lock. The first edge is from the node named BeginUpdateAINode,
which reads as "this node, then `other`" (naming only, [U]).

## 2. Plan for this phase

| Step | Question | Method |
|---|---|---|
| M1 | Who reads HumanGroundData+0x20/+0x98 each frame, and in which job | xrefs to the two fields' writers' struct; the Ground FSM update |
| M2 | How steering (NavigationSteeringUpdate) feeds the same direction/speed for NPCs | decompile `sub_6221D0` down to the IHumanGround call |
| M3 | What turns direction+speed into motion: anim-driven root motion vs CharacterController velocity | follow the Ground state update to BipedComponent / CharacterController |
| M4 | Context switches a remote needs (ground, air, climb, fight, dead) and their entry calls | AIActor context API above, per context id |
| M5 | MP: the same functions in `AC4BFMP.exe` | strings and job names, as in the spawner doc |
