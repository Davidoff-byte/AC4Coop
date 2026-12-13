// AC4Hotswap panel entry points. The standalone overlay (hs_overlay.cpp) calls these; a host overlay such as AC4Main
// can call them instead from its own ImGui frame (same pattern as MainCombat_Key/Shown/Toggle/Panel).
#pragma once
int Hotswap_Key();       // virtual-key code that toggles the panel (ini [Hotswap] Key, default VK_F11)
bool Hotswap_Shown();
void Hotswap_Toggle();
void Hotswap_Panel();    // draws the window; call between ImGui::NewFrame and ImGui::Render
void Hotswap_Init(const char* iniPath);  // reads the ini and installs the game-thread pump; call once at startup
// An extra tab after the item categories (the co-op build adds "Characters"); null = none.
void Hotswap_SetExtraTab(const char* label, void (*draw)());
void Overlay_Start();    // standalone build only
