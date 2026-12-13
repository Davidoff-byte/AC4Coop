// AC4Hotswap "Characters" tab (co-op ASI and standalone): NPC builder-id probe and the narrative-builder swap. See hs_chars.cpp.
#pragma once
#include <cstdint>
#include "hs_env.h"
namespace hs_chars {
void Init(bool probe, bool swap, const hsenv::DevCfg& dev);   // once, before tick::Ready(); probe = [Hotswap] CharacterProbe, swap = CharacterSwap
void Tick(uint64_t nowUs);          // game thread (the hotswap tick module)
void Panel();                       // ImGui, inside the hotswap window's tab bar
}
