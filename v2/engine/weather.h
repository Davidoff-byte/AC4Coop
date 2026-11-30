#pragma once
// Engine layer: weather (sync/weather, [Coop] WorldWeather; docs/v2/evidence/aboard-2026-11-30.md "Weather").
// IDA, AC4BFSP.exe:
//  - WorldAmbianceManager = *(World+0x91C), recognised by +0xB4 == 0x027485B8 (its constructor sub_44E420 at 0x44E53F;
//    TimeOfDayManager derives from it, so no vtable test) (sub_71BB30 caches it there; sub_6C42B0 reads
//    *(*(season+0x24)+0x91C)). +0x28 CurrentSeason (handle), +0xB1 StopRandomTransition: when set, its tick sub_450D70
//    skips the random roll sub_444110 and its reschedule (0x450E3D); +0xB4 -> the shared request block G (0x027485B8);
//    +0xFC a transition is running.
//  - Season: +0x3C the presets (handle containers), u16 count +0x42, +0x4C CurrentWeatherPresetIndex, +0x50
//    WeatherPresetIndexGoal (ops/tools/cidump.py).
//  - The engine's own request (the mission action ActionWeatherPreset, sub_40EBD0): G+0x3D = smooth, then
//    sub_434A90(G, &presetHandle, a3, a4) (thiscall, retn 0Ch): G+0x3C = 1, G+0x40 = the preset, random = (a3 == 0),
//    jump = a4. The manager's tick then calls sub_6C42B0(season, preset, G+0x3D, G+0x4F, G+0x50, G+0x54), which applies
//    it only to its CurrentSeason and a preset of that season's list.
//  - The sea's Beaufort level: the ocean object at ShipPhysicComponent+0x360 (VisualOceanComponent, the one the water
//    query sub_9556B0 reads), +0x48C the blended value (sub_9553D0 -> sub_954FB0). Diagnostics only.
// Game tick only.
#include <cstdint>

namespace v2::engine::weather {

struct State {
    uint16_t presets;      // the current season's preset count
    int8_t   cur, goal;    // CurrentWeatherPresetIndex, WeatherPresetIndexGoal
    uint8_t  busy;         // WorldAmbianceManager+0xFC
    uint8_t  stopRandom;   // +0xB1
};

bool Read(State* s);
void StopRandom(bool on);
bool Request(int index, bool smooth);       // the mission action's route; false when the index is not in the list
float Beaufort(void* shipEnt);              // -1 when unread

}  // namespace v2::engine::weather
