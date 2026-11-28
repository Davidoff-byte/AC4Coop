// DevTools only: [Dev] PuppetStress=N builds, adds, and after 3 s removes a puppet body N times, 3 s apart, starting
// 10 s after the world loads (docs/v2/design/phase2-foot.md, "Open before porting the spawn"). It answers the v1 fault
// (4 of 7 first builds faulted, never diagnosed): with no SEH, a fault crashes the copy and crash_ctx names the address.
// Oracle: "[Puppet] stress done: N built" with no crash; every build leaves the duplication depth where it was.
#include "puppet_stress.h"
#include "../core/config.h"
#include "../core/log.h"
#include "../core/tick.h"
#include "../engine/avatar.h"
#include "../engine/puppet.h"

#include <cstdint>

namespace v2::dev {
namespace {

int      g_left = 0, g_built = 0, g_failed = 0, g_depthBad = 0;
void*    g_body = nullptr;
uint64_t g_nextUs = 0, g_inWorldUs = 0;

void Tick(void*, uint64_t nowUs) {
    if (g_left <= 0 && !g_body) return;
    if (!g_inWorldUs) { g_inWorldUs = nowUs; g_nextUs = nowUs + 10000000; return; }
    if (nowUs < g_nextUs) return;
    g_nextUs = nowUs + 3000000;
    if (g_body) {
        engine::puppet::Remove(g_body);
        LOGI("[Puppet] stress remove %p (guard pad %d, guard calls %u)\n", g_body, engine::puppet::LastGuardPad(),
             engine::puppet::GuardCalls());
        g_body = nullptr;
        if (g_left <= 0) LOGI("[Puppet] stress done: %d built, %d failed, %d depth changes\n", g_built, g_failed, g_depthBad);
        return;
    }
    engine::avatar::Pose p; engine::avatar::Anim a;
    if (!engine::avatar::CaptureLocal(p, a)) { LOGW("[Puppet] stress: no local player\n"); return; }
    --g_left;
    const int d0 = engine::puppet::DupDepth();
    engine::puppet::Fail why;
    void* ent = engine::puppet::Build(why);
    const int d1 = engine::puppet::DupDepth();
    if (d1 != d0) ++g_depthBad;
    if (!ent) { ++g_failed; LOGW("[Puppet] stress build failed: %s (depth %d -> %d)\n", engine::puppet::FailName(why), d0, d1); return; }
    ++g_built;
    const float pos[3] = { p.pos[0] + 2.0f, p.pos[1], p.pos[2] };   // v1 g_offset (phase1.cpp:143)
    engine::puppet::AddToWorld(ent, pos);
    LOGI("[Puppet] stress build %d ok: %p, depth %d -> %d, %d left\n", g_built, ent, d0, d1, g_left);
    g_body = ent;
}

}  // namespace

void InitPuppetStress() {
    const int n = Cfg().devPuppetStress;
    if (n <= 0) return;
    if (!engine::puppet::InstallPadGuard()) { LOGE("[Puppet] stress: pad guard not installed - off\n"); return; }
    g_left = n;
    tick::Register("puppet-stress", 800, &Tick);
    LOGI("[Puppet] stress armed: %d cycles\n", n);
}

}  // namespace v2::dev
