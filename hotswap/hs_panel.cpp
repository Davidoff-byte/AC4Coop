// AC4Hotswap ImGui panel. Draws from the render thread; every game action is queued to the game thread (hs_game.cpp).
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdio>
#include <cstring>
#include <algorithm>
#include "../third_party/imgui/imgui.h"
#include "hs_game.h"
#include "hs_panel.h"

namespace {

int g_key = VK_F11;
bool g_shown = false, g_autoRefreshed = false;
char g_filter[96] = "";
int g_tab = 0;
bool g_onlyLocked = false, g_showIds = false, g_confirmUnlock = false;
int g_count = 1;
hs::Snapshot g_snap;

struct Tab { const char* label; int cat; };   // cat -1 = all, -2 = other
const Tab kTabs[] = {{"Outfits", 0x26}, {"Weapons", 2}, {"Ship", 0x33}, {"Upgrades", 6}, {"Collectibles", 9}, {"Other", -2}, {"All", -1}};

const char* SubName(int cat, int sub) {
    if (cat == 2) return hs::WeaponTypeName(sub);   // a weapon's SubCategory is its WeaponType (sub_1310D00 names)
    if (cat == 9) switch (sub) { case 24: return "art"; case 27: return "map"; }
    if (cat == 0x33) switch (sub) {
        case 0: return "diving bell"; case 1: return "broadside"; case 2: return "bow chasers"; case 4: return "mortars";
        case 5: return "hull armour"; case 6: case 7: case 8: return "shot"; case 9: return "ram"; case 11: return "swivel";
        case 12: return "fire barrels"; case 13: return "harpoon"; case 14: return "rowboat"; case 17: return "sail";
        case 18: return "figurehead"; case 19: return "wheel";
    }
    return nullptr;
}

bool InTab(const hs::Item& it, int cat) {
    if (cat == -1) return true;
    if (cat == -2) return !hs::CategoryName(it.cat);
    return it.cat == cat;
}

bool Matches(const hs::Item& it) {
    if (g_onlyLocked && !it.locked && it.available) return false;
    if (!g_filter[0]) return true;
    char hay[320];
    const char* sn = SubName(it.cat, it.sub);
    _snprintf_s(hay, _TRUNCATE, "%s %s %08X %llX", it.name.c_str(), sn ? sn : "", it.data, (unsigned long long)it.objId);
    for (char* c = hay; *c; ++c) *c = (char)tolower((unsigned char)*c);
    char needle[96]; strcpy_s(needle, g_filter);
    for (char* c = needle; *c; ++c) *c = (char)tolower((unsigned char)*c);
    return strstr(hay, needle) != nullptr;
}

void Tip(const char* t) { if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", t); }

void ItemTable(int cat) {
    std::vector<const hs::Item*> rows;
    for (const auto& it : g_snap.items) if (InTab(it, cat) && Matches(it)) rows.push_back(&it);
    std::sort(rows.begin(), rows.end(), [](const hs::Item* a, const hs::Item* b) {
        if (a->sub != b->sub) return a->sub < b->sub;
        if (a->name.empty() != b->name.empty()) return !a->name.empty();
        return a->name < b->name;
    });
    ImGui::TextDisabled("%d item(s)", (int)rows.size());
    if (cat == 2) {
        ImGui::SameLine();
        if (ImGui::SmallButton("Give rope dart")) {
            int n = 0;
            for (const auto& it : g_snap.items)
                if (it.objId == 0x10DA4FB8Eull || it.objId == 0x9428E04C9ull) { hs::Request(hs::Op::Add, it.data, 1); ++n; }
                else if (it.objId == 0x329B20B6Aull) { hs::Request(hs::Op::Add, it.data, 3); ++n; }
            if (!n) hs::LogLine("Give rope dart: none of its 3 items is in the list (load a save, press Refresh)");
        }
        Tip("Gives the rope dart tool (ACGA_WR_Player-RopeDart 0x10DA4FB8E), its pouch (0x9428E04C9) and 3 rope darts\n"
            "(0x329B20B6A) through the game's inventory add. Filter 'rope' shows the rows.");
    }
    const ImGuiTableFlags tf = ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_Resizable;
    if (!ImGui::BeginTable("items", 4, tf, ImVec2(0, ImGui::GetContentRegionAvail().y - ImGui::GetTextLineHeightWithSpacing() * 7))) return;
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("Item", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("Kind", ImGuiTableColumnFlags_WidthFixed, 120);
    ImGui::TableSetupColumn("State", ImGuiTableColumnFlags_WidthFixed, 110);
    ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, 260);
    ImGui::TableHeadersRow();
    ImGuiListClipper clip;
    clip.Begin((int)rows.size());
    while (clip.Step())
        for (int i = clip.DisplayStart; i < clip.DisplayEnd; ++i) {
            const hs::Item& it = *rows[i];
            ImGui::PushID((int)it.data);
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            if (it.name.empty()) ImGui::TextDisabled("(no name, line %d)", it.nameId);
            else ImGui::TextUnformatted(it.name.c_str());
            if (g_showIds) { ImGui::SameLine(); ImGui::TextDisabled("%08X %s id %llX", it.data, it.src, (unsigned long long)it.objId); }
            ImGui::TableNextColumn();
            const char* cn = hs::CategoryName(it.cat);
            const char* sn = SubName(it.cat, it.sub);
            if (sn) ImGui::TextUnformatted(sn);
            else if (cn) ImGui::Text("%s %d", cn, it.sub);
            else ImGui::Text("cat %d / %d", it.cat, it.sub);
            ImGui::TableNextColumn();
            if (it.locked) ImGui::TextColored(ImVec4(1, 0.55f, 0.4f, 1), "locked");
            else if (!it.available) ImGui::TextColored(ImVec4(1, 0.85f, 0.4f, 1), "unavailable");
            else ImGui::TextColored(ImVec4(0.5f, 1, 0.6f, 1), "available");
            if (it.hasBuilder) { ImGui::SameLine(); ImGui::TextDisabled("[model]"); }
            ImGui::TableNextColumn();
            if (ImGui::SmallButton(it.cat == 0x26 ? "Wear" : "Equip")) hs::Request(hs::Op::Add, it.data, g_count);
            Tip("Gives the item through the game's own inventory add (sub_17F11E0) on the game thread.\n"
                "Outfits: the game's outfit listener swaps the model (respawn of the player, ~0.3 s).");
            ImGui::SameLine();
            if (ImGui::SmallButton("Remove")) hs::Request(hs::Op::Remove, it.data, g_count);
            Tip("Takes it out of the inventory (sub_17F1440).");
            if (it.cat == 2 && hs::HoldableType(it.sub)) {
                ImGui::SameLine();
                if (ImGui::SmallButton("In hand")) hs::Request(hs::Op::Hold, it.data);
                Tip("Puts this weapon in Edward's hand: gives it if it is not built yet, waits up to 4 s for the game to build\n"
                    "it, then the game's own weapon select (sub_16A1000). The log line says PASS or FAIL.");
            }
            if (it.cat != 0x26) {
                ImGui::SameLine();
                if (ImGui::SmallButton("+Rebuild")) hs::Request(hs::Op::AddRebuild, it.data, g_count);
                Tip("Equip, then the game's player rebuild (sub_12F2D30), which reloads weapon templates.");
            }
            ImGui::SameLine();
            ImGui::BeginDisabled(!it.locked && it.available);
            if (ImGui::SmallButton("Unlock")) hs::Request(hs::Op::UnlockOne, it.data);
            ImGui::EndDisabled();
            Tip("Locked = 0 and Available = 1 for this item only (saved with the game).");
            ImGui::PopID();
        }
    ImGui::EndTable();
}

}  // namespace

int Hotswap_Key() { return g_key; }
bool Hotswap_Shown() { return g_shown; }
void Hotswap_Toggle() { g_shown = !g_shown; }

static const char* g_extraLabel = nullptr;
static void (*g_extraDraw)() = nullptr;
void Hotswap_SetExtraTab(const char* label, void (*draw)()) { g_extraLabel = label; g_extraDraw = label ? draw : nullptr; }

void Hotswap_Init(const char* ini) {
    g_key = GetPrivateProfileIntA("Hotswap", "Key", VK_F11, ini);
    g_count = GetPrivateProfileIntA("Hotswap", "Count", 1, ini);
    if (g_count < 1) g_count = 1;
    hs::InstallPump();
}

void Hotswap_Panel() {
    const hs::Snapshot fresh = hs::GetSnapshot();
    if (fresh.version != g_snap.version) g_snap = fresh;
    if (!g_autoRefreshed && hs::PumpInstalled()) { hs::Request(hs::Op::Refresh); g_autoRefreshed = true; }

    ImGui::SetNextWindowPos(ImVec2(60, 60), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(760, 640), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowBgAlpha(0.93f);
    char title[64]; _snprintf_s(title, _TRUNCATE, "AC4 Hotswap  (%s closes)###ac4hotswap", g_key == VK_F11 ? "F11" : "hotkey");
    if (!ImGui::Begin(title, &g_shown, ImGuiWindowFlags_NoCollapse)) { ImGui::End(); return; }

    // status line
    if (!hs::PumpInstalled()) ImGui::TextColored(ImVec4(1, 0.4f, 0.4f, 1), "Game-thread hook not installed: actions are off (see AC4Hotswap.log).");
    else if (!g_snap.ok) ImGui::TextColored(ImVec4(1, 0.85f, 0.4f, 1), "%s", g_snap.version ? g_snap.why : "Waiting for the game thread (load a save)...");
    else ImGui::TextDisabled("%d items | player %08X | outfit %d | game ticks %u%s", (int)g_snap.items.size(), g_snap.player,
                             g_snap.currentOutfit, hs::PumpTicks(), g_snap.skipped ? " | some rows skipped" : "");
    if (ImGui::Button("Refresh")) hs::Request(hs::Op::Refresh);
    Tip("Re-read the item list and its flags (done automatically after every action).");
    ImGui::SameLine();
    if (ImGui::Button("Rebuild player")) hs::Request(hs::Op::Rebuild);
    Tip("The game's own player rebuild request (sub_12F2D30 with the outfit swap's arguments), as after an outfit change.");
    ImGui::SameLine(); ImGui::SetNextItemWidth(220);
    ImGui::InputTextWithHint("##filter", "filter: name, kind, id", g_filter, sizeof g_filter);
    ImGui::SameLine(); ImGui::Checkbox("Locked only", &g_onlyLocked);
    ImGui::SameLine(); ImGui::Checkbox("Ids", &g_showIds);
    ImGui::SameLine(); ImGui::SetNextItemWidth(70); ImGui::InputInt("Count", &g_count, 0); if (g_count < 1) g_count = 1; if (g_count > 99) g_count = 99;
    Tip("How many to give / take per click (ammo, consumables).");

    if (ImGui::BeginTabBar("cats")) {
        for (int t = 0; t < (int)(sizeof kTabs / sizeof kTabs[0]); ++t)
            if (ImGui::BeginTabItem(kTabs[t].label)) { g_tab = t; ItemTable(kTabs[t].cat); ImGui::EndTabItem(); }
        if (g_extraDraw && ImGui::BeginTabItem(g_extraLabel)) { g_extraDraw(); ImGui::EndTabItem(); }
        ImGui::EndTabBar();
    }

    ImGui::Separator();
    ImGui::Checkbox("##arm", &g_confirmUnlock); Tip("Arm the button (it changes your save once you save the game).");
    ImGui::SameLine(); ImGui::BeginDisabled(!g_confirmUnlock);
    if (ImGui::Button("Unlock everything")) { hs::Request(hs::Op::UnlockAll); g_confirmUnlock = false; }
    ImGui::EndDisabled();
    ImGui::SameLine(); ImGui::TextDisabled("Locked=0, Available=1 on every item and category. Saved with the game.");

    const auto log = hs::RecentLog();
    ImGui::BeginChild("log", ImVec2(0, 0), ImGuiChildFlags_Borders);
    for (size_t i = log.size() > 5 ? log.size() - 5 : 0; i < log.size(); ++i) ImGui::TextUnformatted(log[i].c_str());
    ImGui::EndChild();
    ImGui::End();
}
