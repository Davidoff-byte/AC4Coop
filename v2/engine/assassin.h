#pragma once
// Engine layer: assassinations (phase 3E, docs/v2/evidence/combat3e-2026-12-01.md). Read in IDA 2026-12-01 on a copy of
// the SP idb (names from the PS3 linker map scimitar_final.map; every PC address below was read in IDA, not inferred):
//
// The interface. HumanGround (Human+0x720) carries 36 interface pointers at +0x10..+0x9C; QueryInterface (vt 0x026E8AE8
// slot 8, 0x01CB8EB0) answers id 94 with HG+0x74, vtable 0x026E7998 (8 slots, PS3 `HumanGround` secondary vtable at
// offset-to-top -0x74): 0 CanAssassinate(const AssassinationSituation&, bool, V4&, V4&, uint&, bool, bool, bool)
// 0x01D5E370, 1 DoAssassinate(const AssassinationSituation&, uint type, bool, bool) 0x01D790F0, 2 CanGetAssassinated(uint&)
// 0x01D3EB60, 3 DoGetAssassinated(...) 0x01D79160 (argument counts match the PS3 signatures; each lazily makes the FSM at
// this+0x2C = HG+0xA0). Callers reach it as actor->vt[0x48](actor, 94), actor = *(*(entity+0xE8)+0x24) (sub_6F5FF0).
//
// One assassination = two calls (the AI's own one, sub_14BE2A0 case 28, bytes 0x014BE6B6..0x014BE78E):
//   AssassinationSituation s (0x30 bytes: vt 0x02689554, +4 killer handle, +0x28 victim handle; ctor 0x01155700, dtor
//   0x0114A6A0; handles set by 0x0060EA40 (+4) and 0x006283B0 (+0x28) from 0x004096F0 temporaries released by 0x016A8F70)
//   iface->CanAssassinate(&s, 0, &a, &b, &type, 0, 0, 0)
//   sub_1411E80(&s, killer, victim, &a, &b, &type, 0, 0, 0.0f, 1, 0, 0, 0) == 1   (cdecl, 13 args, `add esp,34h`): fills the
//       global AssassinationInteractionData (sub_140EAC0) and hands it, under the victim's lock (+0xD4), to the victim's AI
//       (sub_1769090 on sub_6F5F70(victim)), whose handler 0x01ABD8F0 calls the victim's iface 94 CanGetAssassinated and
//       DoGetAssassinated and answers 1 (paired death) / 2 (the player's other branch); arg 11 = 1 is a test (no call)
//   iface->DoAssassinate(&s, type, 0, 0)
// The player's own path (AssassinTask sub_1AEAF50) is the same with its own flags and also answers 2 with DoAssassinate(.., 1, ..).
#include <cstdint>

namespace v2::engine::assassin {

// sub_1411E80's arguments after the three entities: the victim side's whole input, so another copy can replay it.
struct alignas(16) Params {   // aligned: sub_1411E80 copies a4 / a5 as 16-byte vectors (`*(_OWORD*)(v13+16) = *a4`)
    float    a[4], b[4];   // a4, a5: the two Vector4 CanAssassinate filled
    uint32_t type;         // a6 after the call (the handler may rewrite it)
    uint32_t side;         // a7
    float    f9;           // a9
    uint8_t  b8, b10, b11; // a8, a10 (1 = force the paired death), a11 (1 = test only)
};

// A sub_1411E80 call seen by the watch (any copy, any killer): killer, victim, its parameters and its answer.
struct Seen { void* killer; void* victim; Params p; int32_t answer; uint64_t us; };

// The killer's own update (our player: the player frame). The AI's sequence above with the killer as given. 0 done;
// 1 no actor; 2 no interface 94; 3 CanAssassinate said no; 4 the victim's AI did not answer 1; 5 an exception.
int Assassinate(void* killer, void* victim, Params& out, int32_t& answer, const Params* forced = nullptr);
// The victim's half only (sub_1411E80 with a new situation), for a body whose killer is on another copy: p from that
// copy with b10 = 1 and b11 = 0. 0 = it answered 1; 4 it answered `answer`; 5 an exception.
int Replay(void* killer, void* victim, const Params& p, int32_t& answer);

// DevTools diagnostic: the killer's assassination state path, the u16 words CanAssassinate's dispatch sub_1D5DAD0 reads
// at [[iface94+0x2C]+0x118] +0..+0xA (IDA 2026-12-07: CanAssassinate 0x01D5E370 makes the FSM at iface+0x2C, then
// sub_1D5DAD0 (ecx = the FSM) tests +2 == 2, +4 == 3, +6 in {4, 109, 134}; +4 == 163 with +8 == 167; +4 == 441 with
// +6 == 448; +2 == 617 with +4 == 621; any other path returns 1, a refusal). false when no interface or no FSM yet.
bool KillerPath(void* killer, uint16_t out[6]);
bool InstallWatch();               // init thread: the observe-only hook on 0x01411E80
int  Drain(Seen* out, int cap);    // tick: the calls seen since the last drain (oldest first)

}  // namespace v2::engine::assassin
