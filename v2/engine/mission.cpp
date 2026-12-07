// engine/mission (mission.h): pure reads only.
#include "mission.h"
#include "../core/mem.h"

namespace v2::engine::mission {
namespace mem = v2::mem;

bool Read(Now& o) {
    o = Now{};
    const uint32_t mm = mem::ReadOr<uint32_t>(0x02AC1E8C, 0);
    if (!mm || !mem::Readable((void*)(uintptr_t)mm, 0x134)) return false;
    o.manager = true;
    o.active = mem::ReadOr<uint32_t>(mm + 0x12C, 0);
    o.rebuilding = (mem::ReadOr<uint8_t>(mm + 0x131, 0) & 2) != 0;
    if (o.rebuilding) return true;
    const uint32_t blk = mem::ReadOr<uint32_t>(mm + 0x0C, 0);
    if (!blk || !mem::Readable((void*)(uintptr_t)blk, 0x14)) return true;
    if (mem::ReadOr<int32_t>(blk + 8, 0) >= 0) return true;   // bit 31 clear: no valid mission
    o.instance = mem::ReadOr<uint32_t>(blk, 0);
    o.missionId = mem::ReadOr<uint64_t>(blk + 0x0C, 0);
    o.bound = o.instance != 0;
    if (!o.bound || !mem::Readable((void*)(uintptr_t)o.instance, 0x28)) return true;
    const uint32_t arr = mem::ReadOr<uint32_t>(o.instance + 0x20, 0);
    const uint16_t n = mem::ReadOr<uint16_t>(o.instance + 0x26, 0);
    o.objCount = (uint8_t)(n > 255 ? 255 : n);
    if (!arr || !n || n > 512) return true;
    for (uint16_t i = 0; i < n; ++i) {
        const uint32_t e = mem::ReadOr<uint32_t>(arr + 4u * i, 0);
        if (!e || !mem::Readable((void*)(uintptr_t)e, 0x1C)) return true;   // a bad entry: stop (as sub_67E760 would fault)
        if (!mem::ReadOr<uint8_t>(e + 0x18, 0)) continue;
        o.objIndex = (int16_t)i;
        const uint32_t obj = mem::ReadOr<uint32_t>(e + 0x14, 0);
        if (obj && mem::Readable((void*)(uintptr_t)obj, 0x28)) {
            o.objVt = mem::ReadOr<uint32_t>(obj, 0);
            o.objState = (uint8_t)((mem::ReadOr<uint32_t>(obj + 0x20, 0) >> 10) & 0xF);
        }
        break;
    }
    return true;
}

}  // namespace v2::engine::mission
