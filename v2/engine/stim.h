#pragma once
// Engine layer: AI stimuli and guard sight (docs/v2/design/phase3-combat.md 3c). Ports of v1 PuppetStim::PostFightStim
// (src/puppet_stim.cpp:139-164, the engine's own layout from sub_17B7A80: +0x10 id, +0x0C receiver handle, +0x08 source
// handle) and its broadcast (FireWith mode 2, 76-116, here with the receiver's handle in +0x0C as the engine builds it;
// v1 put the source's handle in both), and of GuardSeesPuppet (src/guard_sight.cpp: three `call World::GetPlayer`
// sites redirected; bytes checked 2026-11-29: E8 -> 0x0070E810 at 0x0103D61D, 0x0103D7A1, 0x0131EFD5).
// Engine calls (decomp/units.json): NewStimulusEvent 00FA3260, EventPost 0064A020, HandlePoolRelease 00A094D0,
// World::GetPlayer 0070E810. Stimulus ids (v1 conflict-gate-2026-11-17 s6): 8 = sight, 257 = fight trigger.
#include <cstdint>

namespace v2::engine::stim {

bool PostStim(void* source, void* receiver, int id);   // one stimulus to one receiver (handles checked)
int  Broadcast(void* source, int id, int maxReceivers, bool sourceInBoth = false, int flags = -1); // flags: a template's u16
// +0x14 whose bits 0x200 and 0x80 the broadcast copies (-1 = the constructor's). To every AI listener within the id's
// radius (v1 mode 2). sourceInBoth: the source's handle in +0x0C too, as the engine's own template broadcast sub_1340E60
// builds it (one stimulus, +0x08 and +0x0C copied from the template, which a shot fills with the shooter for both:
// IDA 2026-11-29 and v1 player-stimuli); default = the receiver's handle there, as sub_17B7A80 builds 257.

// Guard sight: the engine asks "who is the player?" at three sites; the chooser may answer with another body.
// mode 0 = sight request create, 1 = per-update retarget, 2 = detection start; obs = the observer entity; los = the
// line-of-sight (1) or CRLDetect (2) object. Runs on engine threads: snapshot reads only (R3).
using SightChooser = void* (__cdecl*)(void* obs, void* player, int mode, void* los);
bool InstallSight(SightChooser chooser);   // chooser may be null (answer the engine's player); a later non-null one replaces it
// Detection starts (mode 2, 0x0131EFD5 in sub_131EF30, CRLDetect start; IDA 2026-11-30: edx = the guard entity decoded from
// CRLDetect+0x64, ecx its world +0x5C): called after the chooser with the body the detection will target (the engine
// writes it to +0x74 right after, 0x0131F014) and the CRLDetect. Engine threads: snapshot writes only (R3).
using DetectObserver = void (__cdecl*)(void* obs, void* target, void* crlDetect);
void SetDetectObserver(DetectObserver f);
// Per-update sight retargets (mode 1, 0x0103D7A1 in sub_103D760; esi = the CSLineOfSight): called after the chooser with
// the body the guard's player request will hold. The request (los+0xF8) still carries the previous evaluation's flags
// at +0x10 (cone 1, visible 2, blocked 4; v1 guard-perceive-puppet-design 2026-11-27 G1). Engine threads (R3).
using RetargetObserver = void (__cdecl*)(void* obs, void* target, void* los);
void SetRetargetObserver(RetargetObserver f);
uint32_t SightFlags(const void* los);   // *(*(los+0xF8)+0x10), 0 when unreadable
// Raw reads for the chooser (engine threads): entity position (m_GlobalMatrix translation), its world (+0x5C), and the
// body a CRLDetect's reaction was created for (+0x74 handle, v1 DetectKeepTarget).
bool     EntityPos(const void* ent, float out[3]);
uint32_t EntityWorld(const void* ent);
void*    DetectTarget(const void* crlDetect);

}  // namespace v2::engine::stim
