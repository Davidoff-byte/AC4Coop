#pragma once
// engine/savegame: the game's save layer, one level above uplay_r1_loader (IDA, AC4BFSP.exe):
//   0x005180E0 write  thiscall(storage, key, Src, Size) -> al, retn 0Ch: key -> slot (map at storage+0x38), copy Src, XOR
//                     with the 16-byte key at storage+0x24, UPLAY_SAVE_Open(slot, 1) / Write / SetName(sub_5081D0(key)) / Close.
//   0x005183C0 read   thiscall(storage, key, vec*) -> al, retn 8: UPLAY_SAVE_Open(slot, 0), Read in 16 KB chunks appended to
//                     the vector (grown through 0x00A09BC0), XOR-decoded in place, Close.
// Both are reached only through the storage vtable at 0x01E5B024 (thunks 0x00635420 / 0x00635450: key = [obj+0x24];
// 0x00635470 / 0x00635490: key -1). The bytes seen here are plain (before the XOR on write, after it on read).
// Observed in save3dmgames\saves.ini: key 0 = "AC4BF[0]" (the 50 KB game save), key -1 = "AC4BF[-1]" (2.8 KB).
// UNVERIFIED: that key -1 is the profile and key >= 0 the game slots (from the names and sizes only).
//
// The detours run on whatever thread saves or loads (UNVERIFIED which: logged per call); the handlers must not call the
// engine, except Replace, which makes the same 0x00A09BC0 call 0x005183C0 makes on that thread.
#include <cstdint>
#include <vector>

namespace v2::engine::savegame {

struct Vec { uint8_t* ptr; uint32_t size; uint32_t capFlags; };   // 0x005183C0's vector: +0 ptr, +4 size, +8 cap & 0x1FFFFFFF

struct Handlers {
    // after the original read: ok = its result; set *okOut to change what the caller sees
    void (*afterRead)(int key, bool ok, Vec* v, bool* okOut);
    // before the original write: fill `subst` and return true to write those bytes instead of Src/Size
    bool (*beforeWrite)(int key, const uint8_t* src, uint32_t size, std::vector<uint8_t>& subst);
    // after the original write: the bytes actually written and its result
    void (*afterWrite)(int key, const uint8_t* src, uint32_t size, bool ok);
};

bool Install(const Handlers& h);   // init only (HookManager); false = refused (logged by the manifest)
// The vector's contents become p[0..n): size 0, reserve n through 0x00A09BC0 (vec, n, 1, [0x04DD5EE0], 0) as 0x005183C0
// grows it, copy, size n. False = unreadable vector or the reserve did not give n bytes (contents then unchanged).
bool Replace(Vec* v, const uint8_t* p, uint32_t n);

}  // namespace v2::engine::savegame
