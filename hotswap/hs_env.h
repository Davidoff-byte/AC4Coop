// What hs_chars needs from its host. Two implementations: hs_env_coop.cpp (the co-op ASI: v2 hooks / log / puppet / tick)
// and hs_env_sa.cpp (the standalone AC4Hotswap.asi: its own copies of the same engine calls, no v2 code).
#pragma once
#include <cstddef>
#include <cstdint>
namespace hsenv {
struct DevCfg { int controlAt = 0, wearAt = 0; const char* wear = ""; const char* restoreAt = ""; };
void        HostLog(int level, const char* fmt, ...);   // 0 info, 1 warn, 2 error; the host's own log (standalone: none)
const char* Dir();                                       // folder for AC4Hotswap.characters.ini (no trailing slash)
// A pass-through function hook: `len` bytes at va must equal `expect` and be position-independent.
bool        HookFunction(const char* name, uintptr_t va, const uint8_t* expect, size_t len, void* detour, void** original);
// Our own reference to a resource by id, held for the session; the slot holding it when its object is loaded with vtable
// `vt`, else null. `ask` queues one load (sub_A2A6C0) for an id not loaded. Game thread only.
void* const* HeldResource(uint64_t id, uint32_t vt, bool ask, bool* asked = nullptr);
uint64_t    OwnBuilderId();                              // [0x04DEEF94] handle container +0xC (0: none)
bool        Alive(void* ent);                            // entity +0xC8 handle resolves to it and +0x60 != 0
uint32_t    PlayerSwaps();                               // co-op only (standalone 0)
void*       PlayerHuman();                               // co-op only (standalone null)
}
