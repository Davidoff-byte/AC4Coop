#pragma once
// Engine layer: a read-only count of the fight hits the engine posts to chosen bodies (docs/v2/design/phase3-combat.md
// 3c oracle, the first half of 3d). Port of v1 PlayerDamageProbe H1 (src/player_damage_probe.cpp:7-10, 118-205).
// 0x0064A080 (IDA 2026-11-29): `push ebp; mov ebp,esp; mov ecx,[ebp+8]; test ecx,ecx; jz; call sub_5220E0; pop ebp;
// retn 4` = event vt[9] "listener for receiver", reached from EventPost 0x0064A020 as thiscall(ev, recv) (0x64A024
// `mov esi,ecx` .. 0x64A031 `call [vt+24h]`). Shared by FightDamageEvent (vt 0x02700720) and DamageEvent (0x027214B8).
// FightDamageEvent: +0x54 phase (1 = hit, 0x186B390), +0x58 attacker handle (entity = [h+8] < 0 ? [h] : 0).
#include <cstdint>

namespace v2::engine::fight {

constexpr int kSlots = 2;   // S-combat: 0 = the guest's body (puppet), 1 = the local player (context control)

struct HitCounts {
    uint32_t fde;        // FightDamageEvents posted to the slot's body (any phase)
    uint32_t hits;       // of those, phase 1 (a hit)
    uint32_t attackers;  // distinct attacker entities among the hits (up to 16 remembered)
    uint64_t firstFdeUs; // clock::NowUs of the first FDE since the last ArmFirst(), 0 = none yet
    uint32_t loud;       // broadcast templates id 48 posted to the body itself: its own pistol shots (v1 player-stimuli
                         // 2026-11-13: a shot posts 48 then 49 to the shooter; UNVERIFIED that melee never does)
    uint32_t loudFlags;  // 0x10000 | the last such template's u16 +0x14 (0 = none seen)
};

bool InstallHitWatch();                  // init thread
// [Coop] DeadListenerGuard (S-forts integration 2026-12-05, host crash 0x00519E66): a falling tower's state enter
// (sub_1A54760 -> sub_66B3D0 -> sub_65C2F0) broadcast to a guard replica body the engine had freed 50 s before (first
// dword 0xC); 0x0064A080 passed it to sub_5220E0 -> sub_5210A0, which reads the receiver's component list (+0x60, count
// +0x66) and faulted. With the guard on, the detour returns 0 without the original call when the receiver is clearly
// freed: its first dword is not an address in the exe past .text (every live engine object starts with its vtable
// there), or its component list (+0x60) is null. 0 is what 0x0064A080 itself returns for no receiver (0x64A093).
// Pure reads (SafeRead), any thread.
void SetDeadReceiverGuard(bool on);      // init thread
uint32_t DeadReceivers();                // any thread: receivers skipped so far
void Watch(int slot, void* body);        // game tick: the body to count in this slot (nullptr = none)
HitCounts Counts(int slot);              // any thread
void ArmFirst(int slot);                 // game tick: forget firstFdeUs, so the next FDE stamps it
void* LastAttacker(int slot);            // the newest distinct attacker entity among the slot's hits (null = none)

// ---- a body's own fight state machine (v1 FightIntents, phase1.cpp:11277-11320, 12761-12870; live 2026-11-15
// s7-fight-intents: enter/exit 3/3, one attack) ------------------------------------------------------------------------
// HumanGround = *(Human+0x720), vt 0x026E8AE8 at +0, IHumanGround (vt 0x026E7DC0) at +0x10; its FSM *(HG+0xA0) keeps the
// path at *(u16**)(fsm+0x118): path[2] 163 = in a fight, path[4] 173 = attacking. IHumanGround slots (vt read in IDA
// 2026-11-29): 75 CanEnterFight(const Handle&) 0x01D269F0, 76 DoEnterFight(const Handle&) 0x01D79A50, 112 CanExitFight(
// type) 0x01D26B10, 113 DoExitFight(type) 0x01D79C30, 160 PerformCombo(Entity*, count, endCondition, 0) 0x01D505E0.
// CanEnterFight (IDA 2026-11-29): creates the FSM at HG+0xA0 if missing, then sub_1D02DF0(fsm, handle) == 2. That reads
// path[3] (*(u16*)(*(fsm+0x118)+6)) and goes on only in state 4 (sub_1CEDC90), 88 (sub_11A0470) or 135 (sub_16998E0 /
// sub_1699BF0); any other path[3] answers 1 = no, so a body whose path reads 0/0/0/0/0/0 can never enter a fight. State 4
// (the idle path 1/2/3/4/5/6): for a kind-1 body (entity+0x9C & 7, the player avatar kind the puppet carries) no when the
// target is >= 3 m higher or lower; else yes unless the current action (GetActionComponent 0x5FC110, sub_667230) has
// bit 0x20 at +20.
// Calls only on that body's own update (or the game tick for the local player).
constexpr uint16_t kPathFight = 163, kPathAttack = 173;
bool     Path(void* human, uint16_t out[6]);     // false = no HumanGround / unreadable
void*    FocusTarget(void* human);               // the fight's focus body: [fsm+0x74] -> fight, handle at fight+0x1C8
bool     EnterFight(void* human, void* target);  // CanEnterFight then DoEnterFight with the target's own handle (+0xC8)
uint32_t Combo(void* human, void* target);       // PerformCombo(target, 1, 0 = ComboEndCondition_Damage, 0)
bool     ExitFight(void* human);                 // CanExitFight(Normal) then DoExitFight(Normal)
// Which read fails (0 none; 1 no HumanGround at +0x720, 2 its vtables differ, 3 no FSM at +0xA0, 4 no path at fsm+0x118,
// 5 the target's handle does not decode to it); out = HG, vt0, vt10, fsm, path, target handle.
int      Diagnose(void* human, void* target, uint32_t out[6]);

// ---- the FightManager (world +0x8DC; ops/evidence/guard-ai/fightmanager.md) -----------------------------------------
// StartFightFM: the FM's own "start the fight between a and b", sub_1625590 (thiscall(fm, a, b), retn 8; its one caller,
// the FM request handler sub_1625840, passes two entities whose world (+0x5C) is set). It removes a's fighter record,
// starts the conflict (sub_1625330), sets a's status to 1 (sub_1620350: the FM's order 2 needs it) and cross-sets the
// two records' targets (sub_156CB00 both ways). The AI's own conflict action sub_131FC90 calls sub_1625330 from its
// update without the FM lock, so this runs on a's own update. false = no world or FM.
bool StartFightFM(void* a, void* b);
// Raw reads of the FM state around a fighter (any thread): FM, its one target record (fm+0x304), the fighter's record
// (REC = *(*(e+0xE8)+0x98)), its status (+0x2C: 1 = attacking side), its target record (+0x40), its attack token (+0x370),
// and the other entity's record.
struct FmInfo { uint32_t fm, fmTarget, rec, status, recTarget, otherRec; uint8_t token; };
bool FmState(void* fighter, void* other, FmInfo& out);

// ---- the guard's own AI logic (ops/evidence/guard-ai/statechart.md, perception.md) ----------------------------------
// S-combat-own run 9 (2026-11-29): installing a bare CLConflict the way the engine's fight action sub_1C50970 does
// (sub_1342F70 package + sub_73C380) left the guard with an empty logic slot 4, bit 4 clear, no FM record and path 0/0
// for 20 s; every native fighting guard in the same run read slot 4 = CLReaction, bit 4 set, status 1 (FightParams'
// reaction: sub_1343D30 -> sub_1342F70 -> sub_197D230 wraps the conflict in a CLReaction, sub_1322AA0). Not used.
// Reads (any thread): CharacterAI = *(*(e+0xE8)+0x1C); bit 4 of *(*(ai+0x40)) = "in conflict" (descriptor 0x27B5860);
// logic slot 4 = *(*(ai+0x30)+0x10) and its vtable (0x026BA440 CLConflict, 0x026A29E0 CLReaction). A CLReaction made by
// FightParams wraps a CLConflict (sub_197D230 -> sub_1322AA0); childOff/childVt = the first CLConflict pointer found in
// its 0x88 bytes (0 = none).
struct LogicInfo { uint32_t ai, slot4, vt, childVt; uint8_t bit4, childOff; };
bool Logic(void* e, LogicInfo& out);
constexpr uint32_t kVtCLConflict = 0x026BA440u, kVtCLReaction = 0x026A29E0u;

}  // namespace v2::engine::fight
