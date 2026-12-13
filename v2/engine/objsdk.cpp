// engine/objsdk: see objsdk.h. Entry VAs are literals at each call so tools/spine_gate.py sees every engine call (units
// 00527BA0, 00431490, 0070E860, 0070E880, 005A8A80, 005200C0); Gate() proves each against the loaded image first.
#include "objsdk.h"
#include "objsdk_sigs.h"
#include "sigscan.h"
#include "world.h"
#include "../core/config.h"
#include "../core/clock.h"
#include "../core/hooks.h"
#include "../core/log.h"
#include "../core/mem.h"
#include "../core/tick.h"

#include <windows.h>
#include <intrin.h>
#include <atomic>
#include <cmath>
#include <cstring>
#include <cstdio>

namespace v2::engine::objsdk {
namespace {

volatile LONG g_ready = 0;

struct Range { const uint8_t* p; size_t n; };
int CodeRanges(Range* out, int max) {
    const uint8_t* base = (const uint8_t*)GetModuleHandleW(nullptr);
    auto* dos = (const IMAGE_DOS_HEADER*)base;
    if (!base || dos->e_magic != IMAGE_DOS_SIGNATURE) return 0;
    auto* nt = (const IMAGE_NT_HEADERS32*)(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return 0;
    const IMAGE_SECTION_HEADER* s = IMAGE_FIRST_SECTION(nt);
    int n = 0;
    for (unsigned i = 0; i < nt->FileHeader.NumberOfSections && n < max; ++i, ++s)
        if (s->Characteristics & IMAGE_SCN_MEM_EXECUTE) out[n++] = { base + s->VirtualAddress, (size_t)s->Misc.VirtualSize };
    return n;
}

bool CheckEntry(const EntrySig& e, const Range* code, int ncode) {
    const sig::Pattern p = sig::Parse(e.pattern);
    if (!p.ok) { LOGE("[ObjSDK] %-13s pattern does not parse\n", e.name); return false; }
    uint8_t buf[sig::kMaxSig];
    const bool at = mem::Read((const void*)e.va, buf, p.len) && sig::MatchAt(buf, p);
    int hits = 0; uintptr_t first = 0;
    if (e.unique) {
        for (int i = 0; i < ncode && hits < 2; ++i) {
            size_t off = 0;
            const int h = sig::Find(code[i].p, code[i].n, p, &off);
            if (h && !hits) first = (uintptr_t)code[i].p + off;
            hits += h;
        }
    }
    const bool ok = at && (!e.unique || (hits == 1 && first == e.va));
    LOGI("[ObjSDK] %-13s %08X len=%u at_va=%d hits=%d%s -> %s\n", e.name, (unsigned)e.va, (unsigned)p.len, at ? 1 : 0, hits,
         e.unique ? " (unique)" : "", ok ? "ok" : "FAIL");
    return ok;
}

bool On() { return g_ready != 0; }

// ---- probe ---------------------------------------------------------------------------------------------------------
enum Kind : uint8_t { kInst = 1, kAdd = 2 };
struct Rec { uint8_t kind; uint32_t ret0, ret1, ret2; uint32_t templ, ent, world; uint16_t cb; uint8_t flag; uint64_t us; };
constexpr uint32_t kRing = 1024;
struct Slot { std::atomic<uint32_t> seq{0}; Rec r; };
Slot g_ring[kRing];
std::atomic<uint32_t> g_head{0};
uint32_t g_tail = 0;   // tick only
std::atomic<uint32_t> g_inst{0}, g_adds{0}, g_lost{0};
std::atomic<uint32_t> g_ours{0};   // our own calls are not listed

void Push(const Rec& r) {
    const uint32_t i = g_head.fetch_add(1, std::memory_order_relaxed);
    Slot& s = g_ring[i % kRing];
    s.r = r;
    s.seq.store(i + 1, std::memory_order_release);
}

void Callers(uint32_t ret0, Rec& r) {
    void* fr[4] = {};
    // Frame 0 = this detour, 1 = its caller (== ret0's function), 2 and 3 its callers (ebp chain, may be short).
    const USHORT n = RtlCaptureStackBackTrace(1, 3, fr, nullptr);
    r.ret0 = ret0;
    r.ret1 = n >= 2 ? (uint32_t)(uintptr_t)fr[1] : 0;
    r.ret2 = n >= 3 ? (uint32_t)(uintptr_t)fr[2] : 0;
}

typedef int(__thiscall* Inst_t)(void* src, void** out);
Inst_t g_origInst = nullptr;
int __fastcall MyInst(void* src, void*, void** out) {
    const int r = g_origInst(src, out);
    if (g_ours.load(std::memory_order_relaxed) == 0) {
        g_inst.fetch_add(1, std::memory_order_relaxed);
        Rec rec{}; rec.kind = kInst; rec.templ = (uint32_t)(uintptr_t)src;
        rec.ent = out ? mem::ReadOr<uint32_t>((uintptr_t)out, 0) : 0; rec.us = clock::NowUs();
        Callers((uint32_t)(uintptr_t)_ReturnAddress(), rec);
        Push(rec);
    }
    return r;
}

typedef int(__cdecl* QAdd_t)(int world, int ent, int16_t cb, int flag);
QAdd_t g_origAdd = nullptr;
int __cdecl MyAdd(int world, int ent, int16_t cb, int flag) {
    if (g_ours.load(std::memory_order_relaxed) == 0) {
        g_adds.fetch_add(1, std::memory_order_relaxed);
        Rec rec{}; rec.kind = kAdd; rec.ent = (uint32_t)ent; rec.world = (uint32_t)world; rec.cb = (uint16_t)cb;
        rec.flag = (uint8_t)flag; rec.us = clock::NowUs();
        Callers((uint32_t)(uintptr_t)_ReturnAddress(), rec);
        Push(rec);
    }
    return g_origAdd(world, ent, cb, flag);
}

// One line per new (kind, caller, classes) key; counts kept for the summary.
struct Key { uint8_t kind; uint32_t ret0; uint32_t hash; uint32_t n; char what[160]; uint32_t ret1, ret2; };
constexpr int kKeys = 768;
Key g_keys[kKeys];
int g_nkeys = 0;

uint32_t Fnv(const char* s, uint32_t h = 2166136261u) { while (*s) { h ^= (uint8_t)*s++; h *= 16777619u; } return h; }

void Describe(void* ent, char* out, size_t cap) {
    out[0] = 0;
    const char* en = ClassName(ent);
    size_t at = (size_t)_snprintf_s(out, cap, _TRUNCATE, "%s:", en ? en : "?");
    if (at >= cap) return;
    void* comps[24];
    const int n = Components(ent, comps, 24);
    for (int i = 0; i < n && at < cap - 1; ++i) {
        const char* cn = ClassName(comps[i]);
        const int w = _snprintf_s(out + at, cap - at, _TRUNCATE, "%s%s", i ? "," : "", cn ? cn : "?");
        if (w < 0) break;
        at += (size_t)w;
    }
}

void DrainProbe() {
    const uint32_t head = g_head.load(std::memory_order_acquire);
    if (head - g_tail > kRing) { g_lost.fetch_add(head - g_tail - kRing, std::memory_order_relaxed); g_tail = head - kRing; }
    while (g_tail != head) {
        Slot& s = g_ring[g_tail % kRing];
        if (s.seq.load(std::memory_order_acquire) != g_tail + 1) break;
        const Rec r = s.r;
        ++g_tail;
        char what[160];
        Describe((void*)(uintptr_t)r.ent, what, sizeof(what));
        const uint32_t h = Fnv(what, r.ret0 * 2654435761u + r.kind);
        int k = 0;
        for (; k < g_nkeys; ++k) if (g_keys[k].hash == h && g_keys[k].ret0 == r.ret0 && g_keys[k].kind == r.kind) break;
        if (k < g_nkeys) { ++g_keys[k].n; continue; }
        if (g_nkeys < kKeys) {
            Key& n = g_keys[g_nkeys++];
            n.kind = r.kind; n.ret0 = r.ret0; n.ret1 = r.ret1; n.ret2 = r.ret2; n.hash = h; n.n = 1;
            strncpy_s(n.what, what, _TRUNCATE);
        }
        float p[3] = {};
        Position((void*)(uintptr_t)r.ent, p);
        const char* tn = r.templ ? ClassName((void*)(uintptr_t)r.templ) : nullptr;
        LOGI("[ObjProbe] new %s ret %08X <- %08X <- %08X ent %08X templ %08X(%s) world %08X cb %04X flag %u pos %.1f %.1f %.1f | %s\n",
             r.kind == kInst ? "INST" : "ADD ", r.ret0, r.ret1, r.ret2, r.ent, r.templ, tn ? tn : "-", r.world, r.cb, r.flag,
             p[0], p[1], p[2], what);
    }
}

void Summary(uint64_t nowUs) {
    static uint64_t s_last = 0;
    if (nowUs - s_last < 30000000) return;
    s_last = nowUs;
    LOGI("[ObjProbe] summary: %u instantiates, %u world adds, %d keys, %u lost\n", g_inst.load(), g_adds.load(), g_nkeys,
         g_lost.load());
    for (int k = 0; k < g_nkeys; ++k)
        LOGI("[ObjProbe]   %s %08X x%u %s\n", g_keys[k].kind == kInst ? "INST" : "ADD ", g_keys[k].ret0, g_keys[k].n,
             g_keys[k].what);
}

// ---- spawn test ----------------------------------------------------------------------------------------------------
bool GameHasFocus() {
    HWND fg = GetForegroundWindow();
    if (!fg) return false;
    DWORD pid = 0; GetWindowThreadProcessId(fg, &pid);
    return pid == GetCurrentProcessId();
}

// World entity list (world +0x7C container, array at +0x80, count +0x84 of handle records {obj, weak, flags|strong}):
// sub_562110 / sub_55D920 read it that way. Resolve = obj & (flags >> 31).
int WorldEntities(void* world, uint32_t* out, int cap) {
    uint32_t arr = 0, cnt = 0;
    if (!mem::Read((uintptr_t)world + 0x80, &arr) || !mem::Read((uintptr_t)world + 0x84, &cnt) || !arr) return -1;
    if (cnt > 200000) return -2;
    int n = 0;
    for (uint32_t i = 0; i < cnt && n < cap; ++i) {
        const uint32_t rec = mem::ReadOr<uint32_t>(arr + 4u * i, 0);
        int32_t fl = 0; uint32_t obj = 0;
        if (!rec || !mem::Read(rec + 8, &fl) || fl >= 0 || !mem::Read(rec, &obj) || !obj) continue;
        out[n++] = obj;
    }
    return n;
}

constexpr int kMaxEnts = 60000;
uint32_t g_ents[kMaxEnts];

struct Spawned { void* ent; void* templ; float want[3]; uint64_t at; bool checked; char cls[40]; };
Spawned g_sp[16];
int g_nsp = 0;
int g_pass = 0, g_fail = 0;

float Dist2(const float a[3], const float b[3]) {
    const float dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
    return dx * dx + dy * dy + dz * dz;
}

void PlayerFrame(float pos[3], float fwd[3]) {
    void* pe = LocalPlayerEntity();
    pos[0] = pos[1] = pos[2] = 0; fwd[0] = 0; fwd[1] = 1; fwd[2] = 0;
    if (!pe) return;
    Position(pe, pos);
    float row1[3];   // entity matrix +0x10 rows; row 1 (+0x20) taken as forward (UNVERIFIED; the log prints the clone offset)
    if (mem::Read((const void*)((uintptr_t)pe + 0x20), row1, sizeof(row1))) {
        const float l = std::sqrt(row1[0] * row1[0] + row1[1] * row1[1]);
        if (l > 0.1f) { fwd[0] = row1[0] / l; fwd[1] = row1[1] / l; fwd[2] = 0; }
    }
}

// Nearest world entity within maxD of `at` having a component (or entity class) whose name contains `sub`.
void* NearestWith(void* world, const char* sub, const float at[3], float maxD, int* scanned) {
    const int n = WorldEntities(world, g_ents, kMaxEnts);
    if (scanned) *scanned = n;
    void* best = nullptr; float bd = maxD * maxD;
    void* pl = LocalPlayerEntity();
    for (int i = 0; i < n; ++i) {
        void* e = (void*)(uintptr_t)g_ents[i];
        if (e == pl) continue;
        float p[3];
        if (!Position(e, p)) continue;
        const float d = Dist2(p, at);
        if (d >= bd) continue;
        bool hit = false;
        const char* en = ClassName(e);
        if (en && strstr(en, sub)) hit = true;
        void* comps[32];
        const int nc = hit ? 0 : Components(e, comps, 32);
        for (int c = 0; c < nc && !hit; ++c) { const char* cn = ClassName(comps[c]); if (cn && strstr(cn, sub)) hit = true; }
        if (hit) { best = e; bd = d; }
    }
    return best;
}

void Census(void* world, const float at[3], float r) {
    const int n = WorldEntities(world, g_ents, kMaxEnts);
    struct H { const char* name; uint32_t n; };
    static H hist[512]; int nh = 0; int nNear = 0;
    for (int i = 0; i < n; ++i) {
        void* e = (void*)(uintptr_t)g_ents[i];
        float p[3];
        if (!Position(e, p) || Dist2(p, at) > r * r) continue;
        ++nNear;
        void* comps[32];
        const int nc = Components(e, comps, 32);
        for (int c = 0; c < nc; ++c) {
            const char* cn = ClassName(comps[c]);
            if (!cn) continue;
            int k = 0;
            for (; k < nh; ++k) if (hist[k].name == cn) break;
            if (k == nh && nh < 512) hist[nh++] = { cn, 0 };
            if (k < nh) ++hist[k].n;
        }
        char what[160];
        Describe(e, what, sizeof(what));
        if (strstr(what, "Rope") || strstr(what, "Beam") || strstr(what, "Climb") || strstr(what, "Ladder") ||
            strstr(what, "Break") || strstr(what, "Destruct") || strstr(what, "Collectable") || strstr(what, "Chest") ||
            strstr(what, "Barrel") || strstr(what, "Haystack") || strstr(what, "HayStack") || strstr(what, "Navigation"))
            LOGI("[ObjTest] near %08X d=%.1f flags=%08X | %s\n", (unsigned)(uintptr_t)e, std::sqrt(Dist2(p, at)),
                 mem::ReadOr<uint32_t>((uintptr_t)e + 0x50, 0), what);
    }
    LOGI("[ObjTest] census: world %08X list %d entities, %d within %.0f m; %d component classes:\n", (unsigned)(uintptr_t)world,
         n, nNear, r, nh);
    for (int k = 0; k < nh; ++k) LOGI("[ObjTest]   %5u %s\n", hist[k].n, hist[k].name);
}

void SpawnOne(void* world, void* templ, const float target[3], const char* cls) {
    float tp[3];
    if (!Position(templ, tp)) return;
    float gT = tp[2], gW = target[2];
    const bool okT = GroundZ(tp[0], tp[1], tp[2], 30.0f, &gT), okW = GroundZ(target[0], target[1], target[2] + 2.0f, 30.0f, &gW);
    const float above = okT ? tp[2] - gT : 0.0f;
    const float want[3] = { target[0], target[1], (okW ? gW : target[2]) + above };
    g_ours.fetch_add(1);
    void* e = Spawn(templ, world, want[0], want[1], want[2]);
    g_ours.fetch_sub(1);
    char what[160];
    Describe(templ, what, sizeof(what));
    LOGI("[ObjTest] spawn %-18s templ %08X at %.2f %.2f %.2f (template %.2f m above its ground %d, target ground %d) -> %08X | %s\n",
         cls, (unsigned)(uintptr_t)templ, want[0], want[1], want[2], above, okT, okW, (unsigned)(uintptr_t)e, what);
    if (!e) { ++g_fail; return; }
    if (g_nsp < 16) {
        Spawned& s = g_sp[g_nsp++];
        s.ent = e; s.templ = templ; memcpy(s.want, want, sizeof(want)); s.at = clock::NowUs(); s.checked = false;
        strncpy_s(s.cls, cls, _TRUNCATE);
    }
}

void CheckSpawned(void* world, uint64_t nowUs) {
    for (int i = 0; i < g_nsp; ++i) {
        Spawned& s = g_sp[i];
        if (s.checked || nowUs - s.at < 1000000) continue;
        s.checked = true;
        float p[3] = {};
        const bool hasPos = Position(s.ent, p);
        const void* w = WorldOf(s.ent);
        const int m = MemberCount(s.ent);
        const float err = hasPos ? std::sqrt(Dist2(p, s.want)) : -1.0f;
        const bool ok = w == world && m >= 1 && hasPos && err <= 0.10f;
        ok ? ++g_pass : ++g_fail;
        LOGI("[ObjTest] check %-18s ent %08X world %08X(want %08X) members %d pos %.2f %.2f %.2f err %.3f flags %08X -> %s\n",
             s.cls, (unsigned)(uintptr_t)s.ent, (unsigned)(uintptr_t)w, (unsigned)(uintptr_t)world, m, p[0], p[1], p[2], err,
             mem::ReadOr<uint32_t>((uintptr_t)s.ent + 0x50, 0), ok ? "PASS" : "FAIL");
        LOGI("[ObjTest] totals pass %d fail %d\n", g_pass, g_fail);
    }
}

const char* const kWanted[] = { "SwingRope", "Breakable", "Ladder", "Beam", "Destruction", "Haystack" };

void TestTick(void*, uint64_t nowUs) {
    const Config& c = Cfg();
    static uint64_t s_first = 0; static uint32_t s_gen = 0; static bool s_done = false;
    static bool s_f9 = false, s_f10 = false;
    if (!tick::InWorld() || !On()) return;
    if (tick::WorldGen() != s_gen) { s_gen = tick::WorldGen(); s_first = nowUs; s_done = false; g_nsp = 0; }
    void* world = CurrentWorld();
    if (!world) return;
    CheckSpawned(world, nowUs);
    float pos[3], fwd[3];
    if (!s_done && c.devObjectSpawnTest > 0 && nowUs - s_first >= (uint64_t)c.devObjectSpawnTest * 1000000) {
        s_done = true;
        PlayerFrame(pos, fwd);
        LOGI("[ObjTest] start: player %.2f %.2f %.2f fwd %.2f %.2f gen %u\n", pos[0], pos[1], pos[2], fwd[0], fwd[1], s_gen);
        Census(world, pos, 40.0f);
        // Control: the smoke bomb template (GamePlaySettings [0x04DE6D48] +0x540, SmokeBomb_Spawn's own source).
        const uint32_t gps = mem::ReadOr<uint32_t>(0x04DE6D48, 0);
        const uint32_t hrec = gps ? mem::ReadOr<uint32_t>(gps + 0x540, 0) : 0;
        int32_t fl = 0; uint32_t smokeT = 0;
        if (hrec && mem::Read(hrec + 8, &fl) && fl < 0) smokeT = mem::ReadOr<uint32_t>(hrec, 0);
        const float t0[3] = { pos[0] + fwd[0] * 2.0f, pos[1] + fwd[1] * 2.0f, pos[2] };
        if (smokeT) SpawnOne(world, (void*)(uintptr_t)smokeT, t0, "smoke-template");
        else LOGI("[ObjTest] control: no smoke template loaded (GamePlaySettings %08X rec %08X)\n", gps, hrec);
        float d = 4.0f;
        for (const char* w : kWanted) {
            int scanned = 0;
            void* t = NearestWith(world, w, pos, 120.0f, &scanned);
            if (!t) { LOGI("[ObjTest] no '%s' entity within 120 m (%d scanned)\n", w, scanned); continue; }
            const float tgt[3] = { pos[0] + fwd[0] * d, pos[1] + fwd[1] * d, pos[2] };
            d += 2.5f;
            SpawnOne(world, t, tgt, w);
        }
    }
    // Hotkeys: F9 = clone the nearest rope-like entity 4 m in front of us; F10 = remove our last clone.
    const bool f9 = GameHasFocus() && (GetAsyncKeyState(VK_F9) & 0x8000) != 0;
    const bool f10 = GameHasFocus() && (GetAsyncKeyState(VK_F10) & 0x8000) != 0;
    if (f9 && !s_f9 && c.devObjectSpawnTest > 0) {
        PlayerFrame(pos, fwd);
        void* t = NearestWith(world, "SwingRope", pos, 200.0f, nullptr);
        if (!t) t = NearestWith(world, "Rope", pos, 200.0f, nullptr);
        const float tgt[3] = { pos[0] + fwd[0] * 4.0f, pos[1] + fwd[1] * 4.0f, pos[2] };
        if (t) SpawnOne(world, t, tgt, "F9-rope"); else LOGI("[ObjTest] F9: no rope entity within 200 m\n");
    }
    if (f10 && !s_f10 && g_nsp > 0) {
        Spawned& s = g_sp[g_nsp - 1];
        const int r = RemoveFromWorld(s.ent);
        LOGI("[ObjTest] F10: remove %08X (%s) -> %d\n", (unsigned)(uintptr_t)s.ent, s.cls, r);
        --g_nsp;
    }
    s_f9 = f9; s_f10 = f10;
}

void ProbeTick(void*, uint64_t nowUs) { DrainProbe(); Summary(nowUs); }

}  // namespace

bool Gate() {
    Range code[8];
    const int ncode = CodeRanges(code, 8);
    bool ok = ncode > 0;
    for (const EntrySig& e : kEntries) ok = CheckEntry(e, code, ncode) && ok;
    InterlockedExchange(&g_ready, ok ? 1 : 0);
    LOGI("[ObjSDK] gate %s (%d entries)\n", ok ? "PASS" : "FAIL: SDK off", (int)kEntryCount);
    return ok;
}

bool Ready() { return On(); }

void* Instantiate(void* templ) {
    if (!On() || !templ || !mem::Vtable(templ)) return nullptr;
    void* out = nullptr;
    ((int(__thiscall*)(void*, void**))0x00527BA0)(templ, &out);
    return out;
}

int SetPosition(void* ent, float x, float y, float z) {
    if (!On()) return kNotReady;
    if (!ent) return kFailed;
    alignas(16) float v[4] = { x, y, z, mem::ReadOr<float>((uintptr_t)ent + 0x4C, 1.0f) };
    ((int(__thiscall*)(void*, float*))0x00431490)(ent, v);
    return kDone;
}

int AddToWorld(void* world, void* ent) {
    if (!On()) return kNotReady;
    if (!world || !ent) return kFailed;
    ((void(__thiscall*)(void*, void*))0x0070E860)(world, ent);
    return kDone;
}

int RemoveFromWorld(void* ent) {
    if (!On()) return kNotReady;
    void* w = WorldOf(ent);
    if (!w) return kFailed;
    ((void(__thiscall*)(void*, void*))0x0070E880)(w, ent);
    return kDone;
}

void* Spawn(void* templ, void* world, float x, float y, float z) {
    void* e = Instantiate(templ);
    if (!e) return nullptr;
    SetPosition(e, x, y, z);
    AddToWorld(world, e);
    return e;
}

void* WorldOf(void* ent) { return ent ? (void*)(uintptr_t)mem::ReadOr<uint32_t>((uintptr_t)ent + 0x5C, 0) : nullptr; }
int MemberCount(void* ent) { return ent ? mem::ReadOr<int32_t>((uintptr_t)ent + 0xD0, -999) : -999; }
bool Position(void* ent, float out[3]) { return ent && mem::Read((const void*)((uintptr_t)ent + 0x40), out, 12) && std::isfinite(out[0]); }

const char* ClassName(const void* obj) {
    const uint32_t vt = obj ? mem::Vtable(obj) : 0;
    if (vt < 0x00401000 || vt > 0x04F00000) return nullptr;
    const uint32_t fn = mem::ReadOr<uint32_t>(vt + 5 * 4, 0);
    uint8_t b[6];
    if (!fn || !mem::Read((const void*)(uintptr_t)fn, b, 6) || b[5] != 0xC3) return nullptr;
    uint32_t imm; memcpy(&imm, b + 1, 4);
    uint32_t rec = 0;
    if (b[0] == 0xA1) rec = mem::ReadOr<uint32_t>(imm, 0);
    else if (b[0] == 0xB8) rec = imm;
    else return nullptr;
    const uint32_t name = rec ? mem::ReadOr<uint32_t>(rec + 0xC, 0) : 0;
    char probe[2];
    if (name < 0x00401000 || !mem::Read((const void*)(uintptr_t)name, probe, 2)) return nullptr;
    return (const char*)(uintptr_t)name;
}

int Components(void* ent, void** out, int cap) {
    uint32_t arr = 0; uint16_t cnt = 0;
    if (!ent || !mem::Read((uintptr_t)ent + 0x60, &arr) || !mem::Read((uintptr_t)ent + 0x66, &cnt) || !arr) return 0;
    int n = 0;
    for (uint32_t i = 0; i < cnt && n < cap; ++i) {
        const uint32_t c = mem::ReadOr<uint32_t>(arr + 4u * i, 0);
        if (c) out[n++] = (void*)(uintptr_t)c;
    }
    return n;
}

bool HasComponent(void* ent, const char* className) {
    void* comps[32];
    const int n = Components(ent, comps, 32);
    for (int i = 0; i < n; ++i) { const char* cn = ClassName(comps[i]); if (cn && !strcmp(cn, className)) return true; }
    return false;
}

void InitDev() {
    const Config& c = Cfg();
    if (c.devObjectProbe) {
        if (!On()) LOGE("[ObjProbe] gate failed: probe not installed\n");
        else {
            const bool a = hooks::FunctionHook("objsdk", "Instantiate 527BA0 (observe)", 0x00527BA0, kInstantiatePro,
                                               sizeof(kInstantiatePro), (void*)&MyInst, (void**)&g_origInst);
            const bool b = hooks::FunctionHook("objsdk", "QueueAdd 5A8A80 (observe)", 0x005A8A80, kQueueAddPro,
                                               sizeof(kQueueAddPro), (void*)&MyAdd, (void**)&g_origAdd);
            LOGI("[ObjProbe] hooks: instantiate %d, queue add %d\n", a ? 1 : 0, b ? 1 : 0);
            tick::Register("objprobe", 960, &ProbeTick);
        }
    }
    if (c.devObjectSpawnTest > 0) tick::Register("objtest", 961, &TestTick);
}

}  // namespace v2::engine::objsdk
