// core/finite: a transform write the engine can digest. 2026-12-12 (live s6, guest hang on the 3rd fast travel): a job
// thread spun forever in the navmesh line walk sub_66A270 (AC4BFSP 1.05) with both end points NaN (memory dump
// D:\AC4-RE\dumps\hang-15344-205356.dmp: 0x0AF8FC90 / 0x0AF8FCA0 = NaN NaN NaN 0): with NaN the edge tests at
// 0x0066A403..0x0066A46F never step and never end. Whose position was NaN is not in the dump (no heap); every transform
// this mod writes goes through WriteOk so a non-finite one is named in the log, and refused with [Coop] WriteGuard=1.
#pragma once
#include "../engine/HookMath.h"
#include <cmath>
#include <cstdint>

namespace v2::finite {

inline bool Ok(const HookMath::Transform& m) {
    const float* f = &m.M11;
    for (int i = 0; i < 16; ++i) if (!std::isfinite(f[i])) return false;
    return std::fabs(m.M41) < 1.0e6f && std::fabs(m.M42) < 1.0e6f && std::fabs(m.M43) < 1.0e6f;
}

// false: do not write. Logs the first non-finite write of each site (and counts all).
bool WriteOk(const char* site, const void* ent, const HookMath::Transform& m);
uint32_t Refused();
uint32_t Seen();

}  // namespace v2::finite
