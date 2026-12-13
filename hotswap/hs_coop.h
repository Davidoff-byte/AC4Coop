#pragma once
// AC4Hotswap inside the co-op ASI (v2). One call from v2 modules::Init, before tick::Ready.
namespace hs_coop {
// Reads [Hotswap] from AC4Coop.ini (Enabled, Key, Count). Enabled=1: the item list / equip actions run from the co-op
// tick (order 990, after every co-op module; no second detour at 0x016FAACD) and the F11 panel draws from its own
// Present hook (hotswap/hs_overlay.cpp). Log: AC4Hotswap.log in the co-op log directory.
void Init();
}
