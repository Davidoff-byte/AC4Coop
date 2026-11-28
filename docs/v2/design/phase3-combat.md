# v2 phase 3: guards and combat (port plan, 2026-11-28)

Source: the v1 guard/combat port inventory of 2026-11-28 (read at `v1-final` = `f52e297`; `src/phase1.cpp` unless a file
is named). Exit: **S-combat** (ARCHITECTURE s9): the guest attacks → host guards engage within 5 s, >= 3 guard hits on
the guest; guest kills applied 100 %, host kills mirrored 100 %. v1 never measured time-to-engage; its owner session of
2026-11-28 had 4 guest kills applied and 0 guards reacting (`[FI] apply` 0: the carry=2 bug at 12808).

## Steps (each ends with a live oracle)
**3a. Guard stream (host world, guest copies).**
- Host: every 50 ms (time-based; v1 ran every 6th frame at 10 Hz), walk `world->m_EntityManager.m_Entities`; keep
  BhvGenericNPC bodies (vt 0x026E34D8) with a skeleton (0x01E41E58), an AI (`GetEntityAI` 0x006F5F70) with a
  CSrvNPCHealth (vt 0x02712F60 in ai+0x70[ai+0x76]) and a fighter role (entity+0x9C: kind = &7 in {2,3}, role = >>3 &
  0x3F in {1,3,5,6,15,16,17,23,25,28}, v1 7037-7068), within SyncRadiusM of the host player or the guest's avatar.
- Identity: the host gives each guard a NetId (owner 0) keyed by its objId (HandleContainer+0x0C); `Spawned` events
  carry the binding (objId, arch, position); `Removed` when the guard left scope for 10 s. Records `kGuard` (pose,
  hp/max, dead, ground stage, action alias + channel + layer + ratio) at 20 Hz.
- Guest: bind each Spawned guard to a local body: the nearest free BhvGenericNPC of the same arch within 1.5 m, else
  within 12 m (v1 BindRadiusM tpl; s3-guard-identity: R = 12 → nobod 0), and never re-point a live link or give one body
  two guards (v1 BindLock, PASS meanErr 0.16-0.23 m). Spawn keys (12/12 at 0.0 m, static spawns only) come later.
- Drive, on the guard body's own update (R8; v1 did AI-off on the player thread, CR-5): behaviour off + m_DriveEntity
  off while bound, restored on release; matrix from the interpolation buffer (GuardDelayMs 150); alias on change via
  SetTargetAction with the host's channel and layer (v1 GuardActionLane: 89 % played vs 73 %).
- Oracle (S-guards, two copies on the Dry Tortuga dock, 58 pirates there, role 17 = fighter): coverage (records bound)
  >= 80 % of host guards within 40 m of the guest; reconstruction p95 <= 0.10 m; alias kept >= 85 %; 10 min, no crash.
**3b. Kills.** Host kill → `Killed{NetId}` → the guest copy dies through the v1 kill path (SetLife(-1) + flags + death
clip + collision off; proven 17/17). Guest kill / damage on a copy → `DamageRequest{NetId, permille, attacker}` → the
host applies it: v1 OwnerDamage (SetLife) plus, new, the fight stimulus from the attacker's body (the puppet).
DevTools `lifehit` on both sides for the oracle (kills mirrored 100 % both ways).
**3c. Guest-started combat.** On every DamageRequest and on the guest's attack, post stimuli 8 (sight) and 257 (fight
trigger) from the puppet to the victim and its neighbours (v1 PuppetStim layout; the receiver handle in +0x0C, which
v1's broadcast mode 2 got wrong). GuardSeesPuppet (3 call-site redirects of World::GetPlayer: 0x0103D61D, 0x0103D7A1,
0x0131EFD5) and the two keep flags at value 2 (conflict-gate PASS n=2). Oracle S-combat as above.
- Measurement (2026-11-29, written before the first run; `tools/scenarios/S-combat.ps1`): a read-only count of the
  FightDamageEvents the engine posts to the guest's body and to the host's player (hook 0x0064A080, engine/fight; v1
  PlayerDamageProbe H1, which counted "13 guard hits on the puppet"). It runs with Combat=0 too, as the negative control.
  Phase S: the guest hits 3 live bound copies for 5 life each. Phase C: the host hits another fighter and posts stim 257.
  - V (context): phase C gives the host's player >= 1 FDE; else the spot has nobody hostile and the run is INVALID.
  - Arm 1: >= 1 engagement (first FDE on the guest's body after a guest hit) within 5 s, none missed (15 s), >= 3 hits.
  - Arm 0: 0 hits and 0 engagements on the guest's body.
  - Known risk: the save's boot spot (Dry Tortuga dock) has only friendly crew in range (S-kills scans: roles 23); v1's
    soldier runs used a Havana save that no longer loads. A V failure there is expected until a hostile spot is found.
**3d. Guard hits on the guest.** v1 PlayerDamageRelay (host hook 0x0064A080 → event → the guest posts the damage event on
its own player; 13/13). Needs units for 0x0064A080 and the post chain.

## Not ported (failed, dead or probe): GuardPoiFightTarget, FightOrderPuppet, GuardStageApply, GuardPlace, the 3-apply
alias debounce, MirrorVisualDeath, AttackForward (faults at 0x018BD72D), the 4 m nearest-soldier kill fallback.
