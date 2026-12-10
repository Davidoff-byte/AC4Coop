# AC4BFMP.exe replication inventory (what Ubisoft replicates, and what we do not)

2026-12-10. Static only. MP idb `D:\AC4-RE\ida\AC4BFMP.exe.i64` (session 09149f18), SP idb `AC4BFSP.exe.i64`
(session 61ba513f). Nothing in either idb was changed. Builds on `ops/evidence/x360-mp-2014-pdb.md` (X360 2014 MP PDB:
field names, RMC signatures; X360 VAs, leads only), `mp-binary-first-pass.md`, `mp-spawn-internals.md`,
`mp-vs-sp-names-2026-11-23.md`. Tags: **[V]** read in the PC MP idb this pass; **[PDB]** from the X360 PDB file only;
**[UNVERIFIED]** hypothesis.

## Question
Per replicated class in AC4BFMP.exe: which state and events does it replicate, how (master/duplica, migration, remote
creation, relevance), and which of them does our v2 mod not sync (GAP), with the SP class/address to hook.

## Framework (verified, addresses are AC4BFMP.exe PC VAs unless stated)

**Middleware = Quazal Net-Z, rebranded HackNetZ** [V]. Source paths in the exe:
`extern/online/middleware/hacknet/HackNetZ/src/Core/DOCore/{DuplicatedObject,DOClass,ChangeMasterStationOperation,
FaultRecoveryOperation,CreateMasterOperation,UpdateDataSetOperation,CallMethodOperation,Station,StationManager}.cpp`,
`DOCore/CreateDuplicaProcess.h`, `DupSpace/{DuplicationSpace,DefaultCellDDL}.cpp` (strings 0x177F988-0x1787F08). Log
strings: `CREATE_DUPLICA message for %s %x (master is on Station %x)` 0x1784D34, `CREATE_AND_PROMOTE_DUPLICA ...`
0x1785EA0, `MIGRATION message for %s %x: Migrating from station %x to %x` 0x1785E20 (used in sub_124B190),
`ElectNewMaster` 0x177F82C, `FaultRecoveryOperation::m_refNewMaster` 0x17823F4, `RequestIDRangeFromMaster`. Net-Z
vocabulary explains the prefixes: Master/Duplica (D2M, M2D), RMC = remote method call.

**Game layer (Scimitar `engine/gamenet/replication/netproxy.cpp`, `netproxyclass.cpp`; `assassin2/gamenet/
geospace.cpp`, `netstaticobjectspace.cpp`)** [V]:
- Net class registry: `sub_4FFBFB` registers 29 net classes; each class-register fn (0x64 bytes) names the class
  (`sub_C18FB4("NetGenericNPC")`), sets a factory, then calls a per-class `InitClass` wrapper that calls the parent's
  InitClass then its own. 29 call sites of `sub_4FBA02` (complete for the direct-call family).
- `InitClass` declares two things on the NetProxyClass (DOClass):
  1. **Datasets** `sub_C2FDFC(cls, offValue, offShadow, offSerializer, count, flag)` -> `sub_C2A66A` -> registry
     `dword_1B03E9C`. Triple = member value, `m_netproxy_X` shadow, `NetSerializer<T,DatasetNetPolicy<T>>` [PDB names; PC
     triple shape V]. count 1 or 0x7FFFFFFF; meaning of count/flag UNVERIFIED. **111 dataset declarations** (all xrefs
     of 0xC2FDFC; 0xC2A66A has exactly that one caller).
  2. **RMCs** `sub_C3348C(cls, &rmcStatic, "Name")` -> `sub_C3233A` (only caller). **197 RMC registrations** (all xrefs).
     Static RMC record (e.g. `S2C_SetMoveReplicationMode` at 0x1A1B780, filled by static init `sub_136F74C`): `+0 vtbl,
     +4 handler (member fn), +8 adj, +C id (u16 from name hash), +10 name, +14 unpack fn`. Send pattern:
     `sub_4DA518/4DBD34(handler, adj, ctx{off_13864CC, id, flags,...}, args)` then `sub_C31951(proxy+0xC, &rmc, call)`.
     Call flags seen: 2 (SetMoveReplicationMode), 8 (relevance msgs, target one station via `sub_123BAF0`), 1
     (A2M_DetectState); flag decode in `sub_C18DF0` (bit 8 = target station [V], others UNVERIFIED).
  - `cls+0xC4` = ID-pool target: `sub_C18F19` pre-fetches `this[49]-this[50]` DO handles via `sub_1241B80` [V].
    Values: NetGenericNPC 20, NetThrowable 20, NetTreasure 20, NetGameplayCoordinator 20, NetPacman 20, NetPlayer 10,
    NetPickup 10, NetSound 10, static objects (Flag/Elevator/CornerTurn/Trigger) 35, singletons 1. Not a send rate.
  - `sub_4CAC92(cls, space, flags)` puts a class into up to 2 duplication spaces: `sub_4CCF34` (vtbl off_1398B10,
    characters; UNVERIFIED = geospace) and `sub_7336C6` (vtbl off_13C255C = NetStaticObjectSpace). NPC: space A flag 1;
    Player: both spaces flag 4; static objects: static space flag 1.
- Class chain [PDB, consistent with PC wrappers]: NetObject -> NetEntity -> AbstractNetCharacter -> NetCharacter ->
  NetPlayer / NetGenericNPC. PC: NetPlayer wrapper 0x4D7FC1 and NetGenericNPC wrapper 0x4D6732 both call the
  NetCharacter InitClass (0x4C75BA -> 0x4BF90E) first [V]. Flag/Elevator/CornerTurn derive from NetStaticObject
  (0x4D5D97/0x4D5CF9/0x4D5C5B call 0x73B77F first) [V]. Game entity <-> net object: Entity +0x110 INetEntity* [PDB];
  proxy holds the entity handle at +0x44 (`*a1[17]` pattern in 0x4DF639, 0x4F053F) [V].
- **Ownership**: one master station per DO; duplicas elsewhere. Migration = Net-Z `ChangeMasterStation`
  (0x1788908) / `CREATE_AND_PROMOTE_DUPLICA`; master loss = FaultRecovery + `ElectNewMaster` [V strings, chain
  sub_124B190 <- sub_1255490 <- vtable 0x1787CB8]. Game-side trigger `MigrateToPlayer/Station` [PDB]; the game-layer
  caller of the Net-Z migration was NOT reached (chain ends in a Net-Z operation vtable). `GcLSrvNetworkMigration` /
  `GcLSrvNetworkMigrationNPCMode` are **data-class records** (0x1804224 / 0x1804284: name ptr, 0x63CD6E27, hash,
  size 200 / 136) among MP-only logic-service data classes (`GcLSrvMPDetection`, `PuppetActionData`); the name strings
  have 0 code xrefs [V]. They are behaviour-graph parameters, not the migration mechanism.
- **Remote creation**: Net-Z CREATE_DUPLICA by DO class id -> class factory (NetGenericNPC `sub_4F1663` allocates 2672
  bytes, ctor `sub_4EBE48`) [V]. How the duplica binds/spawns its game entity (archetype vs level-placed lookup) is
  UNVERIFIED: NetCharacter carries `SpawnData` [PDB]; `C2S_SetSpawnState`, `C2S_FindOrSpawnVipInLimits` exist [V].
- **Relevance (interest management)** [V] `sub_4F053F`: server loops all characters x players; XY distance^2 vs
  `dword_1A1B684 = 35.0^2` (init `sub_136F5E7` from 0x17E567C) and `dword_1A1B688 = 45.0^2` (`sub_136F5FC` from
  0x17E5680). Beyond **45 m** -> `S2C_GettingIrrelevant` (flag 8, one station); inside **35 m** ->
  `S2C_GettingRelevant(uchar, float, hnzBuffer)` [sig PDB] whose buffer is filled by the character's serializer
  (vtable+104 call at 0x4F08A2) = a **full state snapshot on (re)gaining relevance**. `C2S_NeedsResynchro` asks for it.
- **Movement**: `S2C_SetMoveReplicationMode(uchar)` sender `sub_4DF639` (NetCharacter vtable; also writes a byte at
  entity component +0x125 and proxy +0x394/+0x398), handler `sub_4BFCD3` (`this[230] = mode`) [V]. Modes FULL_MOVE 0,
  STEERING_ALONE 1, STEERING_BLENDED 2; ground movement = steering target + speed extrapolated on the duplica; in-air
  pos + yaw direct [PDB].

## Inventory table (29 classes; D = dataset count, R = RMC count, all [V] from the InitClass decompiles)

| MP class (InitClass) | D / R / pool | What it replicates | SP equivalent (class map / evidence) | Mod syncs? |
|---|---|---|---|---|
| NetCharacter 0x4BF90E | 5 / 18 / - | datasets by order at 0x80, 0xE8, 0x128, 0x1F8 (x2), 0x170 = PlayerPosInAir, EntityRot, Shield, SteeringData, SpawnData+MoveReplicationMode [PDB names, PC offsets V, mapping by order + monotonic 0..0x28 shift UNVERIFIED]; relevance (GettingRelevant/Irrelevant, NeedsResynchro), MoveReplicationMode, OnSendToEntity(DangerEvent) [PDB], shield hit, snare, teleport respawn, silence/mute | SP Human + HumanGround (net slots compiled out, x360 file "PC check") | pose/anim stream (avatar.cpp, Avatar=2) and NPC pose copy (guards.cpp); **no relevance snapshot, no steering model, no DangerEvent** |
| NetPlayer 0x4CE584 | 4+25 / 49 / 10 | 4 large buffers (3408, 7456, 5312, 4272 B: transition/action buffers, names UNVERIFIED) + 25 vector datasets; transitions (S2C_Transition, ledge/climb, die-ragdoll, PostRespawn), custom action enter/exit, status effects (shock, daze, throwing knife, kick, firecrackers, booby trap), interact/kill/break-interaction wishes, conflict query (M2S_HeyWhatAboutThisConflict), defensive lock, behind-look, BlendInMasterCoordinator, A2M_DetectState, abilities | player Human (puppet) | body/anim/gear/status (avatar, status, PuppetGear); assassination pair; smoke daze only; **custom-action binding, other effects, interaction wishes: no** |
| NetGenericNPC 0x4CDD2A | 16 / 17 / 20 | 16 datasets 0x510-0xA2C (PDB: NPCPositionUpdate, Reactions, DetectionInfo, GroupInfo, AcquisitionData, main/exclusive/concurrent character-logic running data; last 3 share one serializer type sub_4DFFDC = the 3 CL blobs, UNVERIFIED); RMCs: collision both ways, RequestPosition, SetGroupTarget, SendDamageKillEvent, EndExclusiveReaction, RemoteConflict, BenchPush, TargetLost, knife/shock effects | SP NPC Human + AIComponent (fighter rec AIC+0x98, nav AIC+0x94 per BRIEF), DetectionComponent 0x01E65810, CLDazedBySmoke 0x0271C278, CLBerserk 0x0270DA10 | ownership, pose+action copy, kills both ways, stealth hand-over, smoke daze (guards/owned/combat/smoke); **AI logic, detection, reactions, group target, bump: no** |
| NetGameInfo 0x4C0463 | 27 / 74 / 1 | session state singleton; conflict and interaction arbitration (R2M_DispatchConflict -> M2A_DispatchConflictResolution (+Unreliable), R2M_WantsToContestConflict, R2M_DispatchInteraction -> M2A_DispatchInteractionStateUpdate, M2A_DispatchGameplayInfoToNewPlayer, C2M_SendAllInteractionInformationToMaster, D2M/M2D_NPCWantsKill); time of day, engine speed, dynamic events, traps, plus MP modes (VIP, skins, teams, scores, rounds, tag, synchro kill, PunkBuster) | none as one class (SP world/mission managers) | time of day (worldtime.cpp), notoriety; **arbitration, engine speed, dynamic events: no** |
| NetPickupObject 0x4C29B6 | 3 / 1 / 10 | pickup state + S2C_GivePickup | ActionPickupItem 0x026BFAB8 | chests/shanties/fragments (collect.cpp), plunder (rewards.cpp); loose pickups no |
| NetThrowableObject 0x72D610 | 1 (80 B) / 0 / 20 | thrown object state | ThrownWeaponEvent 0x026F3990, NPCThrowSmokeBombEvent 0x026BF310 | smoke daze effect only; object flight no |
| NetTreasureObject 0x72D73F | 3 / 4 / 20 | capture spots: RMC_Request/Release/Start/InterruptCapture (owner-arbitrated) | TreasureChestSharingItem 0x026B29B0 (lead) | chest open mirrored (collect.cpp); arbitration of a simultaneous open no |
| NetSoundReplicator 0x72D47B | 0 / 2 / 10 | M2D_PlayMultiSound, M2D_PlayMultiSoundOnEntity | SoundComponent 0x01E6CC50, SendSoundEventAction 0x01E66F70 | melee hit sound only (hitfx.cpp) |
| NetStaticObject 0x736B47 | 1 / 0 / static space | static world object state | per subclass below | - |
| NetElevatorObject 0x4CD35E | 1 / 2 / 35 | AllocElevator/FreeElevator | GcLElevator 0x0270DEF8, ElevatorComponent 0x026ACCE0 | no |
| NetCornerTurnObject 0x4CD2AC | 1 / 2 / 35 | AllocCornerTurn/FreeCornerTurn (exclusive use) | UNVERIFIED (corner-turn navigation object) | no |
| NetTrigger 0x733A39 | 0 / 1 / 35 | OnTrigger | TriggerComponent 0x01E4FD10 | no |
| NetFlagObject 0x4CD410 | 1 / 9 / 35 | Capture/Drop/Respawn/Score/Recover, C2M_WantCapture, M2A_SetCapturingPlayer | fort capture (analog) | FortCapture, Forts (forts.cpp) |
| NetControlPoint 0x4C0084 | 2 / 0 / 10 | control-zone state | fort capture zone (analog) | FortCapture |
| NetGameplayCoordinator 0x4C1E02 | 4 / 0 / 20 | coordinator state (+ NetPlayer M2R_BlendInMasterCoordinator) | AI fight coordinator (coordgate.cpp target) | CoordGate gates our deaths only; state no |
| NetMultiSpawnManager 0x4C2743 | 2 / 4 / 1 | spawn-point arbitration (Ask/Answer/TellServerSpawnIsDone) | respawn | no |
| NetMissionTimedCondition 0x916DAF | 1 / 0 | mission timer | MissionActionPauseConditionTimer 0x0269E1D0, MissionStateTimerUIEvent 0x0272BB70 | MissionObserve measures only |
| NetAbilityManager 0x4BF6B4 | 2 / 0 / 1 | ability state (cooldowns UNVERIFIED) | - | no |
| NetPacmanObject 0x4C291E | 2 / 0 / 20 | MP mode object | - | n/a |
| NetArbitrationManager 0x4BF2F5, NetAccoladeManager 0x4BF776, NetChatter 0x4BFFDA (1 D), NetVoiceChatManager 0x72DA72 (1 D), NetGroupMember 0x4C2655 (1 D, 3 R), NetPlayerActionHistoryManager 0x66D530, NetSessionInfos 0xE52E07 (1 D, 2 R), NetSessionMember 0xE52EB4 (6 D, 3 R) | - | session, chat, ladder, logs, anti-cheat | - | n/a (EOS layer) |
| NetEntity 0xC30386, class at 0xC3032E | 0 / 0 | bases | - | - |

Totals: 29 classes, 111 datasets, 197 RMCs. **Naval: no net class and no ship/naval string in MP** (see Negatives):
our ship, sail, naval-combat and fort-tower sync has no Ubisoft reference design.

## Message / RMC names (197 registrations, by class)
By prefix: (no prefix) 34, M2R 27, S2C 24, M2All 17, C2S 15, U2A 14, M2A 14, R2M 13, D2M 11, M2D 10, C2M 3, O2O 3,
M2S 3, M2M 2, S2M 2, R2All 1, R2A 1, A2S 1, A2M 1, S2All 1. By class: NetGameInfo 74, NetPlayer 49, NetCharacter 18,
NetGenericNPC 17, NetFlagObject 9, NetMultiSpawnManager 4, NetTreasureObject 4, NetArbitrationManager 3,
NetGroupMember 3, NetSessionMember 3, NetCornerTurnObject 2, NetElevatorObject 2, NetSoundReplicator 2,
NetSessionInfos 2, 1 each NetAccoladeManager, NetChatter, NetPickupObject, NetPlayerActionHistoryManager, NetTrigger.
(Note: a `^XX2YY_` regex alone finds 96 names; the M2All/S2All/R2All/D2M/U2A/O2O forms and unprefixed names need the
registration walk.)

- **NetCharacter**: S2C_SetMoveReplicationMode, C2S_SetSpawnState, OnSendToEntity, OnSendDecoyToEntity,
  S2C_GettingIrrelevant, S2C_ActivateMute, S2C_NewStateGlimmerLauncher, M2All_IsSilenced, S2C_GettingRelevant,
  C2S_NeedsResynchro, M2M_OnKilledByGun, C2S_OnShieldHitTaken, C2S_UnSetPlayerHumiliated, M2All_SetCastingTeleportState,
  M2All_UseTeleportRespawn, M2R_SnareEffectEnds, R2All_ApplySnareEffects, R2M_ApplySnareEffectsOnMaster.
- **NetPlayer**: S2C_Transition, S2C_TransitionToLedgeClimb, S2C_TransitFromLedgeOrClimbToDieRagdoll, S2C_PostRespawn,
  S2C_NotifyDamageKill, S2C_NotifyHumiliation, R2M_SendApplyThrowingKnifeEffects, M2All_ApplyShockEffects,
  R2M_SendApplyShockEffects, M2All_ApplyThrowingKnifeEffects, M2All_ApplyDazeEffects, R2M_SendApplyDazeEffects,
  M2R_SendKickVictim, M2R_ChaseExpertActivated, M2R_ResilienceActivation, M2R_ResistanceActivation,
  M2R_SlowedByFirecrackers, M2R_AnimusHackActivation, M2M_BoobyTrapKill, M2R_BoobyTrapRequestStatus,
  M2All_BoobyTrapRemoveTrap, M2R_ForceChaseBreakerSendEvent, R2M_ForceBoobyTrapActivation,
  M2R_ForceChaseBreakerActivation, R2M_ForceLedgeRelease, M2All_WantsKill, M2All_WantsNotifyGameplayInfo,
  M2All_WantsInteract, M2All_WantsBreakInteraction, M2S_HeyWhatAboutThisConflict, M2All_Suicide, M2R_DefensiveLock,
  M2All_Taunt, M2All_StartedNewEvent, M2All_SwapSkinEventWithId, M2R_BlendInMasterCoordinator,
  M2S_UpdateFixedTermContractTimeLimit, M2S_TeleportSpawnPointList, S2M_SetInfected, S2M_SetInfectedAtRoundStart,
  A2M_DetectState, M2R_PerformBehindLook, D2M_SetIsTargetedByLongRangeWeapon, S2C_PrepareForKillAutoTest,
  M2R_OnAbilityEffectActivated, S2All_StartSurvivalAbility, M2R_ReplicateEnterCustomActionState,
  M2R_ReplicateExitCustomActionState, M2R_PlayAnimysHackFX.
- **NetGenericNPC**: M2D_CollidedEvent, D2M_CollidedEvent, D2M_RequestPosition, D2M_UnsetVIP, RMC_SetGroupTarget,
  D2M_RequestSwapSkin, D2M_SendDamageKillEvent, D2M_EndExclusiveReaction, D2M_RemoteConflict, D2M_RequestBenchPush,
  M2A_EmitMPMEssageEvent, U2A_UnblendSomeone, M2A_EmitTargetLostEvent, D2M_MorphCancelsBodyguardOrDecoy,
  R2M_SendAffectedByKnife, M2All_ApplyShockEffects, R2M_SendApplyShockEffects.
- **NetGameInfo** (gameplay-relevant subset; full 74 in the 0x4C0463 decompile): R2M_DispatchConflict,
  M2A_DispatchConflictResolution, M2A_UnreliableDispatchConflictResolution, R2M_WantsToContestConflict,
  D2M_NPCWantsKill, M2D_NPCWantsKill, R2M_DispatchInteraction, M2A_DispatchInteractionStateUpdate,
  M2A_DispatchGameplayInfoToNewPlayer, C2M_SendAllInteractionInformationToMaster, S2C_NotifySetTimeOfDay,
  S2C_ChangeEngineSpeed, S2C_ResetEngineSpeed, S2C_NotifyDynamicEventStart, S2C_NotifyShouldGenerateEvent,
  M2A_TrapExploded, M2A_TrapDeactivated, C2S/S2C_NotifyDamageKill, M2R_RequestChase. Mode-only: VIP x10, skin/team x5,
  score/round/tag/DUAL x12, synchro kill x6, contract/extra time x6, U2A notify x9, autotest x2, PunkBuster O2O x3.
- Others: Flag (Capture, Drop, Respawn, Score, CaptureAndRespawn, Recover, ScoreToAll, C2M_WantCapture,
  M2A_SetCapturingPlayer); MultiSpawn (AskSpawnPointToServer, TellServerSpawnIsDone, AnswerSpawnPointToDuplica,
  M2All_WarmUpTaunt); Treasure (RMC_RequestCaptureSpot, RMC_ReleaseCaptureSpot, RMC_StartCapture,
  RMC_InterruptCapture); Sound (M2D_PlayMultiSound, M2D_PlayMultiSoundOnEntity); Elevator (AllocElevator,
  FreeElevator); CornerTurn (AllocCornerTurn, FreeCornerTurn); Trigger (OnTrigger); Pickup (S2C_GivePickup);
  Arbitration (SendDataToPlayerAboutHimself, SetDataFromPlayerAboutMyself, SendHashToRDVServerAboutPlayer); Chatter
  (PlayVoiceBuffer); GroupMember (JoinSession, BecomeJoining, KickedFromGroup); ActionHistory (U2A_SendLogToAll);
  Accolade (U2A_SendAccoladeValuesToAll); SessionInfos (UpdateSessionHost, PlayerKickedFromGroup); SessionMember
  (UpdateLadderIncome, UpdateLadderClanIncome, AutoKick).

Handlers/senders read: S2C_SetMoveReplicationMode handler 0x4BFCD3, sender 0x4DF639; A2M_DetectState handler 0x4C318C
(NetPlayer: `++word[+0xBAD0]`, set byte +0xBACC), sender 0x8C1F53 (the detection-meter update; sends after detect
state 1 is held > 1500 ms, 0x8C2367); M2R_ReplicateEnterCustomActionState handler 0x4D9140, sender 0x9A7074;
D2M_RemoteConflict sender 0x4E27C6; M2A_DispatchConflictResolution senders 0x626212, 0x62E50B, 0x63B5A7, 0x63FBA7,
0x63FEA9 (the `+4/+8` handler fields of the 0x1A1BD50 record). Static RMC inits: 0x136F74C, 0x137258F, 0x137272D,
0x1371781.

## GAP list (ranked: impact on "same enemies / no duplicates / perfect" divided by cost)

1. **Relevance re-sync snapshot.** MP sends a full serialized character state when an entity enters a player's 35 m
   bubble and drops it past 45 m (0x4F053F; thresholds 0x17E567C / 0x17E5680), plus `C2S_NeedsResynchro`. v2 has a
   join resync only (`owned.cpp:555`, `OwnJoinResync`); `grep resync|snapshot` over `v2/sync` finds nothing else. Add
   a per-guard "full record" (health, dead, fight type, owner, faction, alert, pose) sent when a peer first sees the
   guard within 35 m and on a request. SP hook: our own owned table; state sources already read by guards.cpp.
2. **Interaction / conflict arbitration.** MP routes every contested act (kill, assassinate, interact, break interaction)
   through a master decision (`R2M_DispatchConflict` -> `M2A_DispatchConflictResolution`, `M2All_WantsKill/
   WantsInteract`, `D2M_RemoteConflict`, `D2M/M2D_NPCWantsKill`). v2: kills route to the owner, but there is no
   first-come lock when both players start an assassination / chest / lever on the same target in the same window.
   SP hook: SP conflict entry is not mapped (MP type `AC2MPConflict`, X360 IHumanGround slots 40-44 [PDB]); add a
   lock event keyed by NetId before calling the native start.
3. **NPC awareness / AI-logic state.** MP replicates DetectionInfo, Reactions, GroupInfo, AcquisitionData, main target
   id, group target (`RMC_SetGroupTarget`), target-lost, and the 3 character-logic blobs (16 datasets on NetGenericNPC).
   v2 replicas re-play pose/action and are blind (`ReplicaBlind`); detection meters and search state differ per copy.
   SP hooks: DetectionComponent (class map 0x01E65810), AIComponent fighter record (AIC+0x98), `engine/sense.cpp`
   (sight owner guard). Replicate at least: alert level, main target NetId, group target, search position.
4. **Status effects as request -> master -> all.** MP: shock, daze, throwing knife, snare, kick, firecrackers, booby
   trap (R2M_SendApply*, M2All_Apply*, R2M_SendAffectedByKnife). v2 has smoke daze only (`SmokeSync`). SP effects to
   route the same way: berserk dart (CLBerserk 0x0270DA10, BerserkParams 0x0270B1F8), sleep dart (class not found by
   name; UNVERIFIED), rope dart, thrown knives.
5. **Movement model for replicas.** MP: steering target + speed, extrapolated, three modes, `D2M_RequestPosition`. v2:
   pose copy at 20 Hz with `ReplicaHold`; `PuppetNav` failed (11.6 m sample). Next step: send target/speed and drive
   the SP nav service (CSrvNavigation NavigateToPosition slot 40 [PDB]; PC nav `sub_1780610` slot 16 per evidence).
6. **Custom-action occupancy.** `M2R_ReplicateEnter/ExitCustomActionState(Entity*, NetVector, ulong, bool, NetVector,
   NetVector)` [PDB sig] binds the remote body to a world object (bench, haystack, hiding spot). v2 copies the
   animation alias only, so the object is free on the other copy. SP: ActorCustomActionOperator 0x026FB3D0,
   HayStackComponent 0x026EB238.
7. **Sound events.** NetSoundReplicator replicates arbitrary sounds (on an entity or at a point). v2: melee hit sound
   only. SP: SoundComponent 0x01E6CC50, SendSoundEventAction 0x01E66F70.
8. **NPC bump / push.** `D2M_CollidedEvent`, `M2D_CollidedEvent`, `D2M_RequestBenchPush`: the partner bumping an NPC
   makes the master play the reaction. SP: CSPushInteraction 0x0270D580, CSrvPickpocketBump 0x02706498. Whether
   the SP puppet already bumps host NPCs natively is UNVERIFIED.
9. **World objects.** Elevators, corner turns and triggers are replicated (exclusive Alloc/Free; OnTrigger). v2: none.
   SP: GcLElevator 0x0270DEF8, ElevatorComponent 0x026ACCE0, TriggerComponent 0x01E4FD10.
10. **Throwables in flight and loose pickups.** NetThrowableObject (80 B dataset), NetPickupObject (3 datasets,
    S2C_GivePickup). SP: ThrownWeaponEvent 0x026F3990, NPCThrowSmokeBombEvent 0x026BF310, ActionPickupItem 0x026BFAB8.
11. **Mission timers.** NetMissionTimedCondition. v2 observes missions only. SP: MissionActionPauseConditionTimer
    0x0269E1D0, MissionStateTimerUIEvent 0x0272BB70.
12. **Engine speed and dynamic events.** `S2C_ChangeEngineSpeed/ResetEngineSpeed`, `S2C_NotifyDynamicEventStart/
    ShouldGenerateEvent`. SP time-scale and world-event spawner addresses not mapped.
13. Lower: spawn-point arbitration (NetMultiSpawnManager), coordinator state (NetGameplayCoordinator, 4 datasets;
    v2 CoordGate only gates our deaths), ability cooldowns (NetAbilityManager).

Already covered by v2 (no GAP): player body/anim/gear/status, damage and kills both ways (MP `D2M_SendDamageKillEvent`,
`S2C_NotifyDamageKill`), capture of forts (MP flag/control point analog), time of day (`S2C_NotifySetTimeOfDay`),
weather (no MP counterpart), chest opening, ownership with migration (v2's own; MP uses Net-Z master change).

## Negatives (METHOD / COVERED / NAMES)
- **No naval net class in MP.** METHOD `find_regex` (case-insensitive) `^Net[A-Za-z]*(Ship|Boat|Naval|Sail|Cannon|
  Vehicle|Weather|Time|Door|Chest|Projectile|Fx|FX)` and `Naval|Broadside|ShipHull|GcLShip|Jackdaw|SailComponent`.
  COVERED AC4BFMP.exe string table (80,077). NAMES as listed. Result 0 naval hits; positive control
  NetMissionTimedCondition returned by the same query. Code-level: the 29-class registry `sub_4FFBFB` has no ship class
  (all 29 named above). NEGATIVE (MP only).
- **No replication layer in SP.** METHOD `find_regex` on AC4BFSP.exe for `^Net(Character|GenericNPC|Player|Entity|
  GameInfo|...)$|hacknetz|HackNetZ|DuplicatedObject|DuplicationSpace|CREATE_DUPLICA|ChangeMasterStation|M2R_|R2M_|
  S2C_|C2S_|M2A_|D2M_|M2D_|RMC_` and `NetworkMigration|MPDetection|GettingRelevant|SteeringData|DuplicaInCustomAction|
  MoveReplication`. COVERED SP string table (110,374). Result 0; positive control `GcLSrvDistanceMonitor` (0x2695F88)
  found in SP by the same tool. NEGATIVE for names (SP only); code absence rests on the earlier vtable check
  (x360-mp-2014-pdb.md "PC check").
- **RMC and dataset counts are complete for the direct-call family**: all xrefs of 0xC3348C (197), 0xC2FDFC (111),
  0xC3233A (1 caller), 0xC2A66A (1 caller), 0x4FBA02 (29). NOT COVERED: registration via function pointers or inlined
  copies of 0xC3233A (none seen). UNPROVEN beyond that family.
- **GcLSrvNetworkMigration names have no code xref**: `xrefs_to` 0x13A2C70 / 0x13A2C90 = 0; `find_bytes` of the
  pointers finds one record each (0x1804284 / 0x1804224). Positive control: `xrefs_to` on NetCharacter's string returned 2.

## UNVERIFIED
- Mapping of NetCharacter/NetGenericNPC PC dataset offsets to PDB field names (order + offset shift only).
- Meaning of dataset `count` (1 / 0x7FFFFFFF) and `flag`; RMC call-flag bits other than 8; `cls+0x75` byte.
- Duplica entity binding/spawn path; game-layer caller of Net-Z migration; space A = geospace.
- Whether MP runs detection meters on duplica NPCs (A2M_DetectState is sent from the meter update; master gating not read).
- `S2C_SetMoveReplicationMode` mode 1/2 effects in `sub_4E3C7C` (states 13/12) beyond the PDB enum.

## Next
1. Decompile the NetGenericNPC dataset serializers (types at 0x4C3BB8..0x4C3D18, 0x4DFFAF/0x4DFFDC/0x4E000C) to name
   each of the 16 NPC datasets on PC; this turns GAP 3 into a field list.
2. Read `M2A_DispatchConflictResolution` senders (0x626212 ...) to get the conflict record, then find the SP conflict
   entry for GAP 2.
3. Read the NetCharacter serializer at vtable+104 (called 0x4F08A2) for the exact relevance snapshot (GAP 1).
4. Follow NetObject vtable slot 4 EventDuplicaCreated [PDB] on PC to close the duplica spawn question.
