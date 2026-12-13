// AC4Hotswap "Characters" (co-op build only): harvest NPC EntityBuilder ids, and wear one as the player's model.
// Static evidence: hotswap/RE-NOTES.md "Character skins". Every engine call runs on the game thread (the co-op tick).
//
// Probe ([Hotswap] CharacterProbe=1): a pass-through hook on EntityBuilder::BuildEntityWithSelector 0x005FAC00 (the only
// xref is EntityBuilder vtable slot 17, 0x01E577D4). When it is called from the SpawningParams build sub_46D8E0 (return
// address 0x0046D928, `call [vt+0x44]` with ecx = builder, push edx = &out, push ecx = params+0x3C), the builder's handle
// is params+0x4C, so its object id is that container's +0xC/+0x10. Each build (entity, builder, id, params vtable) goes to
// a ring; the tick lists the live ones near the player.
//
// Wear ([Hotswap] CharacterSwap=1): the narrative route. sub_130B400(PPM, &worldHandle, &builderSlot) writes the world's
// WorldSpawnedCharacterInfo +0xC NarrativePlayerEntityBuilder (as ActionSetPlayerEntityBuilder's sub_11B76C0 does), then
// sub_12F2D30(world, 1, 0) asks for the player rebuild; sub_12F9C90 then loads that builder by id with the engine's loader.
// Guard: the builder must be held through puppet::HeldResource (the engine's own reference + load ask) and its object must
// have the EntityBuilder vtable 0x01E57790. Restore = the same write with the null container 0x04DD5F8C (mode 1, sub_11C2C50).
// UNVERIFIED live: whether a builder made for an NPC gives a player the game can drive (RE-NOTES live test).
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <intrin.h>
#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <string>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <vector>
#include "hs_chars.h"
#include "hs_game.h"
#include "../third_party/imgui/imgui.h"
#include "../v2/core/hooks.h"
#include "../v2/core/mem.h"
#include "../v2/core/log.h"
#include "../v2/core/paths.h"
#include "../v2/engine/npc.h"
#include "../v2/engine/puppet.h"

#pragma intrinsic(_ReturnAddress)

namespace hs_chars {
namespace {

namespace mem = v2::mem;

constexpr uintptr_t kBuildVa        = 0x005FAC00;
constexpr uintptr_t kSpawnBuildRet  = 0x0046D928;   // after `call eax` in sub_46D8E0
constexpr uint32_t  kEntityBuilderVt = 0x01E57790;
constexpr uintptr_t kPpmGlobal      = 0x04DEEDDC;
constexpr uintptr_t kNullHc         = 0x04DD5F8C;
constexpr uintptr_t kHandleMgr      = 0x04DD5FA0;
constexpr uintptr_t kMakeHandle     = 0x00A0BDE0;
constexpr uintptr_t kFreeHandle     = 0x00A094D0;
constexpr uintptr_t kGetWorld       = 0x0054D4D0;
constexpr uintptr_t kWorldPlayer    = 0x0070E810;
constexpr uintptr_t kSetNarrative   = 0x0130B400;   // thiscall(PPM, HC** world, HC** builder)
constexpr uintptr_t kRespawnPlayer  = 0x012F2D30;   // stdcall(World*, char, int)

// ---------------------------------------------------------------- capture ring (any thread)
struct Built { void* ent; void* builder; uint64_t id; uint32_t paramsVt; };
constexpr unsigned kRing = 512;
Built g_ring[kRing];
volatile LONG g_ringN = 0;

using BuildFn = int(__thiscall*)(void*, void**, void*);
BuildFn g_orig = nullptr;

void Record(void* builder, void** out, void* sel, void* ret) {
    Built b{};
    b.builder = builder;
    mem::Read(out, &b.ent, sizeof b.ent);
    if ((uintptr_t)ret == kSpawnBuildRet && sel) {
        const uintptr_t params = (uintptr_t)sel - 0x3C;
        const uint32_t hc = mem::ReadOr<uint32_t>(params + 0x4C, 0u);
        if (hc && mem::HandleObject((const void*)(uintptr_t)hc) == builder) mem::Read((const void*)(uintptr_t)(hc + 0xC), &b.id, sizeof b.id);
        b.paramsVt = mem::ReadOr<uint32_t>(params, 0u);
    }
    if (!b.ent) return;
    const LONG i = InterlockedIncrement(&g_ringN) - 1;
    g_ring[(unsigned)i % kRing] = b;
}

int __fastcall BuildDetour(void* builder, void* /*edx*/, void** out, void* sel) {
    void* ret = _ReturnAddress();
    const int r = g_orig(builder, out, sel);
    Record(builder, out, sel, ret);
    return r;
}

// ---------------------------------------------------------------- state shared with the panel
struct Near { float dist; uint64_t id; void* ent; uint32_t paramsVt; };
struct Saved { std::string name; uint64_t id; };
std::mutex g_mx;
std::vector<Near> g_near;
std::vector<Saved> g_saved;
std::string g_status;
bool g_probe = false, g_swap = false;
char g_file[MAX_PATH] = {};

enum class Act { None, Wear, Restore };
struct Req { Act act; uint64_t id; char label[64]; };
std::vector<Req> g_reqs;   // under g_mx

void Status(const char* fmt, ...) {
    char b[300]; va_list a; va_start(a, fmt); _vsnprintf_s(b, _TRUNCATE, fmt, a); va_end(a);
    { std::lock_guard<std::mutex> l(g_mx); g_status = b; }
    hs::LogLine("[Chars] %s", b);
    LOGI("[Chars] %s\n", b);
}

void LoadSaved() {
    std::vector<Saved> v;
    char keys[4096] = {};
    GetPrivateProfileStringA("Characters", nullptr, "", keys, sizeof keys, g_file);
    for (const char* k = keys; *k; k += strlen(k) + 1) {
        char val[64] = {};
        GetPrivateProfileStringA("Characters", k, "", val, sizeof val, g_file);
        const uint64_t id = _strtoui64(val, nullptr, 16);
        if (id) v.push_back(Saved{k, id});
    }
    std::lock_guard<std::mutex> l(g_mx);
    g_saved = v;
}
void SaveAs(const char* name, uint64_t id) {
    char val[32]; _snprintf_s(val, _TRUNCATE, "%016llX", (unsigned long long)id);
    WritePrivateProfileStringA("Characters", name, val, g_file);
    LoadSaved();
    hs::LogLine("[Chars] saved %s = %s in %s", name, val, g_file);
}

// ---------------------------------------------------------------- engine calls (game thread, SEH-guarded)
uint32_t CallGetWorld() { __try { return ((uint32_t(__cdecl*)())kGetWorld)(); } __except (EXCEPTION_EXECUTE_HANDLER) { return 0; } }
uint32_t CallGetPlayer(uint32_t w) {
    if (!w) return 0;
    __try { return ((uint32_t(__thiscall*)(uint32_t))kWorldPlayer)(w); } __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}
uint32_t CallMakeHandle(uint32_t obj) {
    __try { return ((uint32_t(__thiscall*)(void*, uint32_t, uint32_t, uint32_t))kMakeHandle)((void*)kHandleMgr, 0, 0, obj); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}
void ReleaseHandle(uint32_t hc) {   // the engine idiom (sub_11B76C0 end): dec +4; at 0 with (+8 & 0xFFFFFF) == 0, sub_A094D0
    if (!hc || hc == kNullHc) return;
    __try {
        if (!InterlockedDecrement((volatile LONG*)(uintptr_t)(hc + 4)) && (*(volatile uint32_t*)(uintptr_t)(hc + 8) & 0xFFFFFF) == 0)
            ((void(__thiscall*)(void*, uint32_t))kFreeHandle)((void*)kHandleMgr, hc);
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}
bool CallSetNarrative(uint32_t ppm, uint32_t* worldSlot, void* const* builderSlot) {
    __try { ((void(__thiscall*)(uint32_t, uint32_t*, void* const*))kSetNarrative)(ppm, worldSlot, builderSlot); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool CallRespawn(uint32_t world) {
    __try { ((void(__stdcall*)(uint32_t, char, uint32_t))kRespawnPlayer)(world, 1, 0); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

void DoWear(uint64_t id, const char* label, bool restore) {
    const uint32_t ppm = mem::ReadOr<uint32_t>(kPpmGlobal, 0u);
    const uint32_t world = CallGetWorld();
    const uint32_t player = CallGetPlayer(world);
    if (!ppm || !world || !player) { Status("%s: no PPM / world / player (load a save first)", label); return; }
    if (mem::ReadOr<uint32_t>(player + 0x5C, 0u) != world) { Status("%s: player+0x5C is not the current world - not called", label); return; }
    static const uint32_t s_null = (uint32_t)kNullHc;
    void* const* slot = (void* const*)&s_null;
    if (!restore) {
        bool asked = false;
        slot = v2::engine::puppet::HeldResource(id, kEntityBuilderVt, true, &asked);
        void* obj = slot ? mem::HandleObject(*slot) : nullptr;
        if (!slot || !obj) {
            Status("%s: builder %016llX not loaded yet%s - press Wear again in a few seconds", label, (unsigned long long)id,
                   asked ? " (the engine's loader was asked)" : "");
            return;
        }
        if (mem::Vtable(obj) != kEntityBuilderVt) {
            Status("%s: object %p of id %016llX has vtable %08X, not EntityBuilder %08X - refused", label, obj, (unsigned long long)id,
                   mem::Vtable(obj), kEntityBuilderVt);
            return;
        }
    }
    uint32_t worldHc = CallMakeHandle(world);
    if (!worldHc) { Status("%s: no handle for the world - not called", label); return; }
    const bool ok = CallSetNarrative(ppm, &worldHc, slot);
    ReleaseHandle(worldHc);
    if (!ok) { Status("%s: EXCEPTION in sub_130B400 - rebuild not asked", label); return; }
    const bool rok = CallRespawn(world);
    Status("%s: narrative builder of world %08X = %s, rebuild sub_12F2D30(world, 1, 0)%s (player was %08X)", label, world,
           restore ? "none (Edward)" : label, rok ? "" : " -> EXCEPTION", player);
}

}  // namespace

// ---------------------------------------------------------------- public
void Init(bool probe, bool swap) {
    g_probe = probe; g_swap = swap;
    _snprintf_s(g_file, _TRUNCATE, "%s\\AC4Hotswap.characters.ini", Paths::ModuleDir());
    LoadSaved();
    if (probe) {
        static const uint8_t kExpect[7] = {0x55, 0x8B, 0xEC, 0x56, 0x8B, 0x75, 0x0C};   // push ebp; mov ebp,esp; push esi; mov esi,[ebp+0Ch]
        void* orig = nullptr;
        if (v2::hooks::FunctionHook("hotswap", "EntityBuilder::BuildEntityWithSelector capture", kBuildVa, kExpect, sizeof kExpect,
                                    (void*)&BuildDetour, &orig)) {
            g_orig = (BuildFn)orig;
            LOGI("[Chars] probe on: builds captured at 0x005FAC00; names saved to %s\n", g_file);
        } else {
            g_probe = false;
            LOGE("[Chars] probe: the hook at 0x005FAC00 was refused (bytes differ or another hook) - probe off\n");
        }
    }
    if (swap) LOGW("[Chars] CharacterSwap on: Wear writes the narrative player builder (UNVERIFIED live; Restore Edward undoes it)\n");
}

void Tick(uint64_t nowUs) {
    // queued actions
    std::vector<Req> reqs;
    { std::lock_guard<std::mutex> l(g_mx); reqs.swap(g_reqs); }
    for (const Req& r : reqs) DoWear(r.id, r.label, r.act == Act::Restore);
    // the nearby list, once a second
    static uint64_t s_last = 0;
    if (!g_probe || nowUs - s_last < 1000000) return;
    s_last = nowUs;
    const uint32_t player = CallGetPlayer(CallGetWorld());
    float pp[3] = {};
    if (!player || !mem::Read((const void*)(uintptr_t)(player + 0x40), pp, sizeof pp)) return;
    std::vector<Near> v;
    const LONG n = g_ringN;
    const LONG from = n > (LONG)kRing ? n - (LONG)kRing : 0;
    for (LONG i = from; i < n; ++i) {
        const Built b = g_ring[(unsigned)i % kRing];
        if (!b.ent || (uint32_t)(uintptr_t)b.ent == player || !v2::engine::npc::Alive(b.ent)) continue;
        bool dup = false;
        for (const Near& x : v) if (x.ent == b.ent) { dup = true; break; }
        if (dup) continue;
        float p[3];
        if (!mem::Read((const char*)b.ent + 0x40, p, sizeof p)) continue;
        const float d = sqrtf((p[0] - pp[0]) * (p[0] - pp[0]) + (p[1] - pp[1]) * (p[1] - pp[1]) + (p[2] - pp[2]) * (p[2] - pp[2]));
        if (!(d < 60.0f)) continue;
        v.push_back(Near{d, b.id, b.ent, b.paramsVt});
    }
    std::sort(v.begin(), v.end(), [](const Near& a, const Near& b) { return a.dist < b.dist; });
    // log the nearest when it changes (the harvest line)
    static void* s_nearest = nullptr;
    if (!v.empty() && v[0].ent != s_nearest && v[0].dist < 5.0f) {
        s_nearest = v[0].ent;
        LOGI("[Chars] nearest built NPC %.1f m: entity %p builder id %016llX params vt %08X\n", v[0].dist, v[0].ent,
             (unsigned long long)v[0].id, v[0].paramsVt);
        hs::LogLine("[Chars] nearest %.1f m: builder id %016llX (entity %p)", v[0].dist, (unsigned long long)v[0].id, v[0].ent);
    }
    std::lock_guard<std::mutex> l(g_mx);
    g_near.swap(v);
}

void Panel() {
    static const char* const kNames[] = {"Blackbeard", "Adewale", "Anne Bonny", "Mary Read (James Kidd)", "Walpole", "Ah Tabai"};
    static int s_pick = 0;
    std::vector<Near> nearV; std::vector<Saved> saved; std::string status;
    { std::lock_guard<std::mutex> l(g_mx); nearV = g_near; saved = g_saved; status = g_status; }
    auto post = [](Act a, uint64_t id, const char* label) {
        Req r{a, id, {}}; strncpy_s(r.label, label, _TRUNCATE);
        std::lock_guard<std::mutex> l(g_mx);
        if (g_reqs.size() < 8) g_reqs.push_back(r);
    };
    ImGui::TextWrapped("Wear another character's body: the game's story-character slot (sub_130B400) + a player rebuild. "
                       "UNTESTED live. Back up your save first.");
    if (!status.empty()) ImGui::TextColored(ImVec4(1, 0.85f, 0.4f, 1), "%s", status.c_str());
    ImGui::BeginDisabled(!g_swap);
    if (ImGui::Button("Restore Edward")) post(Act::Restore, 0, "Restore Edward");
    ImGui::SameLine();
    if (ImGui::Button("Control: Edward's own model")) {
        const uint64_t own = v2::engine::puppet::OwnBuilderId();
        post(Act::Wear, own, "Control (own builder)");
    }
    ImGui::EndDisabled();
    if (!g_swap) { ImGui::SameLine(); ImGui::TextDisabled("([Hotswap] CharacterSwap=1 enables these)"); }

    ImGui::SeparatorText("Known characters");
    if (saved.empty()) ImGui::TextDisabled("none yet: stand next to one (probe on) and Save it below");
    for (size_t i = 0; i < saved.size(); ++i) {
        ImGui::PushID((int)i);
        ImGui::Text("%-24s %016llX", saved[i].name.c_str(), (unsigned long long)saved[i].id);
        ImGui::SameLine(); ImGui::BeginDisabled(!g_swap);
        if (ImGui::SmallButton("Wear")) post(Act::Wear, saved[i].id, saved[i].name.c_str());
        ImGui::EndDisabled();
        ImGui::PopID();
    }

    ImGui::SeparatorText("Nearby built NPCs (probe)");
    if (!g_probe) { ImGui::TextDisabled("[Hotswap] CharacterProbe=1 turns the probe on (needs a restart)"); return; }
    ImGui::SetNextItemWidth(220); ImGui::Combo("save the selected row as", &s_pick, kNames, (int)(sizeof kNames / sizeof kNames[0]));
    if (ImGui::BeginTable("near", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY, ImVec2(0, 220))) {
        ImGui::TableSetupColumn("m"); ImGui::TableSetupColumn("builder id"); ImGui::TableSetupColumn("params vt"); ImGui::TableSetupColumn("");
        ImGui::TableHeadersRow();
        for (size_t i = 0; i < nearV.size() && i < 40; ++i) {
            const Near& x = nearV[i];
            ImGui::PushID((int)i + 1000);
            ImGui::TableNextRow();
            ImGui::TableNextColumn(); ImGui::Text("%.1f", x.dist);
            ImGui::TableNextColumn(); if (x.id) ImGui::Text("%016llX", (unsigned long long)x.id); else ImGui::TextDisabled("(not a spawn build)");
            ImGui::TableNextColumn(); ImGui::Text("%08X", x.paramsVt);
            ImGui::TableNextColumn();
            ImGui::BeginDisabled(!x.id);
            if (ImGui::SmallButton("Save")) SaveAs(kNames[s_pick], x.id);
            ImGui::EndDisabled();
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
}

}  // namespace hs_chars
