#pragma once
// Engine layer: the story mission the local copy is in (read-only). Pure reads (mem::Read), game tick, no engine calls.
// IDA 2026-12-07 (AC4BFSP.exe; ops/evidence/mission-manager-map.md):
//   MissionManager* MM = *(u32*)0x02AC1E8C           getter 0x0061EDC0 (mov eax,[2AC1E8C]; retn); set by the Init 0x00632BF0
//   MM+0x0C  handle block of the bound mission:      block+0 instance, block+8 bit 31 = valid, block+0x0C u64 ObjectID
//            (sub_623C90 0x00623C90: ecx=[MM+0C]; eax=[ecx+8]; ecx=[ecx]; sar eax,1F; and ecx,eax; jnz sub_67E760)
//   instance+0x20 entry array, u16 count +0x26; the current objective = the first entry whose byte +0x18 != 0, its
//            object at entry+0x14 (sub_67E760 0x0067E760)
//   MM+0x12C the active mission instance (written by sub_6288B0 0x006288B0, 10 callers); MM+0x131 bit 1 = objectives being
//            rebuilt (set and cleared in 0x0062A930): read nothing while it is set
//   A state field (bits 10..13 of the qword at +0x20) is set by 0x0072F370 (thiscall obj, char state; 6 = completed, from
//   Complete 0x0072FD70). Which object type 0x0072F370's `this` is (the objective entry's object or another) is UNVERIFIED,
//   so objState below is read from the objective object only as a measurement.
#include <cstdint>

namespace v2::engine::mission {

struct Now {
    bool     manager = false;   // MM present
    bool     bound = false;     // a valid mission handle at MM+0x0C
    bool     rebuilding = false;// MM+0x131 bit 1
    uint64_t missionId = 0;     // block+0x0C
    uint32_t instance = 0;      // block+0
    uint32_t active = 0;        // MM+0x12C
    uint8_t  objCount = 0;      // instance+0x26 (capped 255)
    int16_t  objIndex = -1;     // the first live entry, -1 none
    uint32_t objVt = 0;         // the objective object's vtable
    uint8_t  objState = 0xFF;   // ((qword)[obj+0x20] >> 10) & 0xF, 0xFF unread (UNVERIFIED meaning, see above)
};

bool Read(Now& out);   // false when no manager; game tick
}  // namespace v2::engine::mission
