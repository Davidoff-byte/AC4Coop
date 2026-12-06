#pragma once
#include <cstddef>
// Engine layer: melee hit FX and hit sounds (phase 3E, docs/v2/evidence/combat3e-2026-12-01.md). Read in IDA 2026-12-01
// (names from the PS3 linker map; every PC address read in IDA):
//   The ATTACKER's fight scope plays them (PS3 fsm_humanground::FightScope): Enter_AttackHit -> PlayHitFX (PC 0x01812FD0,
//   reached from 0x01D26E6B) and Update_ComboAttackHit_Main (PC 0x01853E60) -> SpawnUnarmedBlood (0x0182C6E0) /
//   SpawnBlood(bool a3, bool a4, bool a5) (0x0182C0F0, thiscall, 3 stack args). The victim's own fight scope adds FX on a
//   WeaponBloodEvent (PS3 Exec_Fight_On_ReceiveWeaponBloodEvent). A body another copy drives runs none of these states.
//   SpawnBlood's scope: attacker = *(*(*scope+0x108)+4), target = handle at scope+0x1B8, weapon = handle at
//   *(scope+4)+0x60, weapon type = scope+0x1D8 (0 or 11: the attacker stands in for the weapon).
//   HumanFxPackStartFX = 0x01260540, cdecl(FXHandle* out, Entity* src, Entity* tgt, getter): the getter is a HumanFXPack
//   accessor (PS3 GetSwordHitSourceHitFX +0x134 = PC 0x017FCBD0, Target +0x138 = 0x017FCBE0, Weapon +0x13C = 0x017FCBF0,
//   UnarmedHitTarget +0x1A8 = 0x017FCC90; byte patterns `8D 81 xx xx 00 00 C3`, unique). 127 call sites.
//   SpawnBlood, a normal hit (a3 = 0), 0x0182C510..0x0182C652: pos = target position + 1.4 m z (0x0181DD20);
//   StartFX(&h, target, target, 0x017FCBE0); mgr = 0x006802B0(h by value); mgr->0x0067CE70(h by value, 0x466780C0, &pos);
//   with a5: SoundInstance si (ctor 0x006F79A0); set = 0x00F9DDA0(type, weapon or attacker, attacker); si fields from
//   set+0x6B8/0x6C0/0x6C4/0x6C8/0x6CC; si.0x006FC9A0(target); dtor 0x006F8E80. a3 = 1 uses set+0x6A0.. and getter 0x017FCBC0.
#include <cstdint>

namespace v2::engine::hitfx {

// One SpawnBlood call as the engine made it (any copy).
struct Blood { void* attacker; void* target; void* weapon; uint32_t weaponType; uint8_t a3, a4, a5; uint64_t us; };

constexpr int kWatch = 8;
struct FxCount { uint32_t hitAsTarget, hitAsSource, otherAsTarget, otherAsSource; };

bool InstallWatch();                 // init thread: observe-only hooks on 0x01260540 and 0x0182C0F0
int  DrainBlood(Blood* out, int cap);   // tick
void Watch(int slot, void* body);    // tick: StartFX calls with this body as source or target are counted in slot
FxCount Counts(int slot);            // any thread
uint32_t LastHitGetter();            // the newest hit getter seen for a watched body (0 = none)
int GetterStats(char* buf, size_t n);  // " <getter> real/empty" per hit getter seen (2026-12-06 probe); any thread
uint32_t HitTotal();                 // StartFX calls with a hit getter, any bodies, since start

// The tick: FightScope::SpawnBlood's FX for a relayed hit (see hitfx.cpp): the attacker's own (bit 8 when an instance),
// the target's, and a player target's (bit 32); bit 1: any FX instance; bit 16: any real handle. With a5 its hit sound on
// `target` (bit 2: played; bit 4: the sound set resolved). `weapon` may be null (the attacker stands in, as the engine does
// for types 0 and 11).
int  Replay(void* attacker, void* target, void* weapon, uint32_t weaponType, uint8_t a3, uint8_t a4, uint8_t a5);

// The weapon entity a body's own fight scope would use: handle at *(*(Human+0x720)+8)+0x60. The scope ctor 0x01D47180
// copies {+0, +4, +8} from the FSM's 0x1C block (fsm+0x10), which HumanGround slot 11 (0x01D2EEF0) fills with
// {*(HG+4), a2, sub_138D3D0(a2)} while it stores HG+8 = a2 and HG+0xC = sub_138D3D0(a2): so the scope's +4 is HG+8.
// (The first guess, HG+0xC, read null on all 7 hits of the FX control while the scope's weapon was set.)
void* WeaponOf(void* human);

}  // namespace v2::engine::hitfx
