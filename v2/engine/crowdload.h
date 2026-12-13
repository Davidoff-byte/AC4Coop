#pragma once
// [Coop] CivLoadRadiusM / CivLoadKeepM (2026-12-13, krys: "change the game's loading"; docs/v2/design/civilian-relay.md
// "Load radius"). The crowd population's radii come from three getters on the population object (CrowdHerder+0x68 calls
// them), each reading the settings object S = *(*(this+4)+0x904), cached at this+0x11C:
//   0x01C0DD10  inner keep radius  S+0x40, 15.0 without S  (the despawn test sub_19644E0 keeps every member inside it)
//   0x01C0DD50  outer radius       S+0x44, 60.0 without S  (members past it despawn; spawn tests in sub_19792A0)
//   0x01C0DD90  outer radius, capped by a zone override (+0x184 when the flag at +0x18C is set, sub_6E32A0)
// Between inner and outer a member is kept only while on screen (sub_639650(pos, 3)). Each getter is hooked (expected
// bytes checked) and returns max(original, the flag) - a zone override below the vanilla outer radius is kept.
// The member count is a separate cap (sub_19792A0: *(*(herder+0xA4)+0x924)+0x1C), not raised here.
#include <cstdint>

namespace v2::engine::crowdload {

bool Install(float outerM, float keepM);   // init only; 0 = vanilla for that radius
struct Seen { float outerOrig, outerNow, innerOrig, innerNow; uint32_t calls; };
Seen Last();                                // the last values the hooked getters returned (diagnostics)

}  // namespace v2::engine::crowdload
