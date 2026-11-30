#pragma once
// Engine layer: a map icon that follows an entity ([Coop] PartnerMarker, sync/marker). IDA, AC4BFSP.exe (an agent's
// static pass, the calls re-checked):
//  - MapIconManager = *(0x04DFB174) (set by its constructor at 0x014E3A1C); +0x10 the icon settings handles (u16 count
//    +0x16), +0xA8 UseLegacyMapMarkers (the add / remove calls then take the old map-marker events themselves).
//  - An icon's key is a MapMarkerKey {HandleCell* entity; u8 index} (8 bytes); the entity's own handle cell is ent+0xC8.
//    A new icon follows its key's entity (flags 0x10080009, sub_1071820; position = the key entity's, sub_109F720).
//  - Settings: sub_181A6A0(&outCell, type) (cdecl) returns mgr+0x10[type] with a reference; type 0x29 is the moving
//    escort / follow NPC marker (GcLEscort +0x7C, GcLFollow +0x144 default).
//  - Add: sub_18661B0(delay, &key, settingsCell, blink, known, 0, priority) (cdecl; posts MapIconActivateEvent, handled
//    by sub_14D2B60 on the event queue); modes 0 keep, 1 default, 2 on, 3 off. Remove: sub_18600E0(delay, &key) (cdecl).
//    A handle cell's reference is released with sub_16A8F70(&cell) (thiscall).
// Game tick only.
#include <cstdint>

namespace v2::engine::mapicon {

struct Key { uint32_t cell; uint8_t index; uint8_t pad[3]; };   // MapMarkerKey

bool Add(Key* key, void* ent, uint8_t index, uint32_t type);   // false: no manager, no cell, or no settings for that type
void Remove(Key* key);                                         // posts the remove and releases the key's reference
int  LegacyMode();                                             // *(u8*)(mgr+0xA8); -1 when there is no manager

}  // namespace v2::engine::mapicon
