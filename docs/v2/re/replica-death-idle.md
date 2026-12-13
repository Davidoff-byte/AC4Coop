# Replica death: what puts the idle back on a taken body (open)

Status 2026-12-13: followed up in `docs/v2/evidence/dead-guards-2026-12-13.md` (cause: Take leaves the Human update and its
Ground chart running; fix ReplicaDieHold refuses engine action requests at 0x0065DCB0 / 0x0065DC80). Was 2026-12-12: leads only, nothing here is verified as THE cause. IDA SP 1.05 (`AC4BFSP.exe.i64`).

## Symptom (live 2026-12-12, sessions 5-6, host logs 14828 / 12992)
A dead replica (ReplicaDie=2, body taken: behaviour component off, CharacterController m_DriveEntity=false) gets the
owner's death action via `ActionComponent::SetTargetAction` (0x006625D0). On some bodies the idle 0x5BE5AA3E becomes
current again ~60 ms after each request (255-280 replays, the death action never current on layer 0).

## Where 0x5BE5AA3E is requested (byte search `3E AA E5 5B`, 4 hits, SP only; MP not checked)
- `sub_FC5620` (0x00FC56B8): the default idle alias picker of a human; returns 0x5BE5AA3E unless a component (vt+72 id 17)
  and two checks pass, then 0x21535189-family / 0x2710C346-family aliases.
- `sub_FFA620`: enters a ground locomotion sub-state: sets flags, builds transition params (blend 0.2 s, flags |1 |0x40),
  then `SetTargetAction(sub_FC5620(), 0, params, 0xFFFF, 3)` and `sub_FFA470`. Called only from `sub_1D01A70` (a state
  object that lazily allocates a 0x100 controller at +0x54, then calls sub_FFA620 every time: an OnEnter).
- `sub_1C6B000`: `SetTargetAction(0x5BE5AA3E, 0, 0, 0xFFFF, 3)`; case 5 of the switch `sub_1CA1C80` (called from
  `sub_1CA85E0`); siblings in the switch play 0xAE38xxxx aliases (sub_1C5FD30).
- `sub_FE9220` (0x00FE9632): locomotion update (atan2 of a move vector at +0x10/+0x18...), uses sub_FC5620's result.

## SetTargetAction path
0x006625D0 -> `sub_65DCB0(alias, a3 flags, a4 params, a5 channel, a6, 0)`: a3 bit 0x40000 skips an alias remap
(`sub_501060`), the action is resolved (`sub_489970` / `sub_48EEC0`), then `sub_658CA0(action, a3, a4, a5, a6, a7)`.
The engine's idle requests pass a6 = 3; our replays pass the owner's plan.layer and ActionTransition 0 (no params).
UNVERIFIED: whether a6 is a priority that decides which request wins.

## Next static steps
1. Decompile `sub_658CA0`: what a6 does, and whether a pending request with a higher value blocks a later one.
2. Find the vtable holding `sub_1D01A70` (data xref) and the statechart that enters it: which event re-enters the
   locomotion state on a body whose behaviour is off (likely "current action ended / interrupted").
3. Same for `sub_1CA85E0` (switch case 5).
