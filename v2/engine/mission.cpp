// engine/mission (mission.h): pure reads, one observe-only hook (0x0072F370), one engine call on the tick (GetObjectID).
#include "mission.h"
#include "../core/clock.h"
#include "../core/hooks.h"
#include "../core/mem.h"
#include "scimitar/ManagedObject.h"

#include <atomic>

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

// ---- the setter watch (R3 in the detour: pure reads and atomics) --------------------------------------------------------
namespace {
typedef int(__thiscall* Set_t)(void*, char);
Set_t g_origSet = nullptr;
constexpr uint32_t kRing = 64;
struct Slot { std::atomic<uint32_t> seq{0}; Change c; };
Slot g_ring[kRing];
std::atomic<uint32_t> g_head{0};
uint32_t g_tail = 0;   // tick only

int __fastcall MySet(void* obj, void*, char state) {
    const uint8_t from = (uint8_t)((mem::ReadOr<uint32_t>((uintptr_t)obj + 0x20, 0) >> 10) & 0xF);
    const int r = g_origSet(obj, state);
    const uint32_t i = g_head.fetch_add(1, std::memory_order_relaxed);
    Slot& sl = g_ring[i % kRing];
    sl.c.obj = obj; sl.c.vt = mem::ReadOr<uint32_t>((uintptr_t)obj, 0); sl.c.from = from; sl.c.to = (uint8_t)(state & 0xF);
    sl.c.us = clock::NowUs();
    sl.seq.store(i + 1, std::memory_order_release);
    return r;
}
}  // namespace

bool InstallWatch() {
    static int s_done = -1;
    if (s_done >= 0) return s_done == 1;
    static const uint8_t kPrologue[6] = { 0x55, 0x8B, 0xEC, 0x53, 0x56, 0x57 };   // push ebp; mov ebp,esp; push ebx; push esi; push edi
    s_done = hooks::FunctionHook("mission", "ObjectiveSetState", 0x0072F370, kPrologue, sizeof(kPrologue), (void*)&MySet,
                                 (void**)&g_origSet) ? 1 : 0;
    return s_done == 1;
}

int Drain(Change* out, int cap) {
    int n = 0;
    while (n < cap) {
        Slot& sl = g_ring[g_tail % kRing];
        if (sl.seq.load(std::memory_order_acquire) != g_tail + 1) break;
        out[n++] = sl.c;
        ++g_tail;
    }
    const uint32_t head = g_head.load(std::memory_order_relaxed);
    if (head - g_tail > kRing) g_tail = head - kRing;   // a writer far ahead: the overwritten ones are lost
    return n;
}

uint64_t ObjectIdOf(void* obj, uint32_t vt) {
    if (!obj || !mem::Readable(obj, 0x28) || mem::ReadOr<uint32_t>((uintptr_t)obj, 0) != vt) return 0;
    return ((ManagedObject*)obj)->GetObjectID();   // engine 0x009F0B50 -> 0x00A200D0(obj, 0, 1): no id is minted
}

}  // namespace v2::engine::mission
