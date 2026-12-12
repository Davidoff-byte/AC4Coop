// core/finite (finite.h).
#include "finite.h"
#include "config.h"
#include "log.h"
#include "crash_ctx.h"

#include <atomic>
#include <cstring>

namespace v2::finite {
namespace {
std::atomic<uint32_t> g_seen{0}, g_refused{0};
constexpr int kSites = 16;
const char* g_logged[kSites] = {};
std::atomic<int> g_nLogged{0};
}  // namespace

bool WriteOk(const char* site, const void* ent, const HookMath::Transform& m) {
    if (Ok(m)) return true;
    g_seen.fetch_add(1, std::memory_order_relaxed);
    bool first = true;
    const int n = g_nLogged.load(std::memory_order_acquire);
    for (int i = 0; i < n && i < kSites; ++i) if (g_logged[i] == site) { first = false; break; }
    if (first && n < kSites) {
        g_logged[n] = site; g_nLogged.store(n + 1, std::memory_order_release);
        CrashCtx::Crumb("non-finite write", (uint32_t)(uintptr_t)ent, 0);
        LOGW("[Guard] non-finite transform write at %s on %p: pos %f %f %f row0 %f %f %f (%s)\n", site, ent, m.M41, m.M42, m.M43,
             m.M11, m.M12, m.M13, Cfg().writeGuard ? "refused" : "written: [Coop] WriteGuard=0");
    }
    if (!Cfg().writeGuard) return true;
    g_refused.fetch_add(1, std::memory_order_relaxed);
    return false;
}

uint32_t Refused() { return g_refused.load(std::memory_order_relaxed); }
uint32_t Seen() { return g_seen.load(std::memory_order_relaxed); }

}  // namespace v2::finite
