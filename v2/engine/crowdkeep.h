#pragma once
// [Coop] CivKeepPaired (2026-12-13, civilian-relay.md addendum 6). The CrowdHerder despawns a member through
// sub_195F160(herder, record) (mode 4 when the request is in state 4/5). Its two routine deciders - the radius test
// sub_19644E0 (via sub_194E9B0) and the age/density pass sub_1972150 (inline copy of the same test) - first skip any member
// that is "kept": its entity handle is in the herder's keep list (herder+0xA0, count u16 +0xA6, add sub_1958390, no remove
// found in the herder range) or its AI (sub_6F5F70: entity+0xE8 -> +0x1C) answers true from vt[15] (+0x3C). The relocation
// passes sub_196EE20 / sub_19704A0 check the same. vt[15] is sub_0169EB60 `xor al,al; ret` (no stack args) on
// AbstractEntityAI 0x01E72108, AbstractCharacterAI 0x01E69D88 and CharacterAI 0x026D3CD8.
// Keep: the AI object of each paired body gets a copy of its vtable whose slot 15 is `mov al,1; ret`; only when its slot 15
// is exactly 0x0169EB60. The original vtable is put back (compare-and-swap, readable only) when the pairing ends.
// Not covered (they do not consult the keep test): sub_195F450 (+0xB0 list), sub_195F400, sub_1972010, sub_196F200,
// sub_1969830, sub_19699B0.
// Observer: a function hook on 0x0195F160 counts the despawns that hit a paired body (with the keep on or off).
#include <cstdint>

namespace v2::engine::crowdkeep {

bool Install(bool keep);                        // init only; the observer always, the keep when `keep`
void SetPaired(void* const* ents, int n, uint32_t worldGen);   // game tick: the guest's paired replica bodies now
struct Stats { uint32_t despawns, lostPaired, kept, keptNow, noSeam, restored, restoreSkipped, vtCopies; };
Stats Get();

}  // namespace v2::engine::crowdkeep
