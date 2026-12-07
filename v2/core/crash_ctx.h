#pragma once
// Read-only crash recorder, always on in v2 (main.cpp calls Init). On an access violation of the EXECUTE kind (a call
// through a freed or null object), or a read/write fault whose instruction is inside the game exe, it writes the
// registers, the stack and the objects the registers and stack point at to AC4Coop_crashctx_<pid>_<n>.txt in the log
// directory (at most 3 per process), and lets the exception continue exactly as before. It changes no engine state.
// WHY: the Windows crash dump of this game holds no heap, so the freed object and its owner cannot be read from it
// (crashes 2026-11-12 15:58 and 16:07).
#include <cstdint>

namespace CrashCtx {
    void Init();   // DllMain attach, after the build gate
    // Breadcrumbs (2026-11-30, crash 0x0134E162): a lock-free ring of the last 64 events, printed by the recorder. Safe
    // on any thread (no I/O, no allocation, no lock); `tag` must be a string literal. With frames, the caller's ebp
    // chain (12 return addresses) is kept too.
    void Crumb(const char* tag, uint32_t a, uint32_t b, bool frames = false);
    // Extra memory for the recorder (init only, up to 8): `len` bytes at `addr`, or with `deref` at *(uint32_t*)addr.
    void Watch(const char* name, uintptr_t addr, uint32_t len, bool deref);
}
