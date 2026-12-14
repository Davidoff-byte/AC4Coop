// hs_env for the co-op ASI: the v2 implementations.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdarg>
#include <cstdio>
#include "hs_env.h"
#include "../v2/core/hooks.h"
#include "../v2/core/log.h"
#include "../v2/core/paths.h"
#include "../v2/core/tick.h"
#include "../v2/engine/npc.h"
#include "../v2/engine/puppet.h"
namespace hsenv {
void HostLog(int level, const char* fmt, ...) {
    char b[600]; va_list a; va_start(a, fmt); _vsnprintf_s(b, _TRUNCATE, fmt, a); va_end(a);
    if (level >= 2) LOGE("%s\n", b); else if (level == 1) LOGW("%s\n", b); else LOGI("%s\n", b);
}
const char* Dir() { return Paths::ModuleDir(); }
bool HookFunction(const char* name, uintptr_t va, const uint8_t* expect, size_t len, void* detour, void** original) {
    return v2::hooks::FunctionHook("hotswap", name, va, expect, len, detour, original);
}
void* const* HeldResource(uint64_t id, uint32_t vt, bool ask, bool* asked) { return v2::engine::puppet::HeldResource(id, vt, ask, asked); }
uint64_t OwnBuilderId() { return v2::engine::puppet::OwnBuilderId(); }
bool Alive(void* ent) { return v2::engine::npc::Alive(ent); }
uint32_t PlayerSwaps() { return v2::tick::PlayerSwaps(); }
void* PlayerHuman() { return v2::tick::PlayerHuman(); }
}  // namespace hsenv
