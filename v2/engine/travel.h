#pragma once
// Engine layer: fast travel ([Coop] TravelFollow, sync/travel; docs/v2/design/travel-together.md). Static map, IDA on
// AC4BFSP.exe, 2026-12-01 (every address re-read there):
//  - FastTravelManager = *(0x04E376F4) (vt 0x0271A5F8): +0x8 its FastTravelEntry handles (u32 array, u16 count +0xE),
//    +0x12 FastTravelDisabled (byte; sub_1781690 / sub_17816A0 write it, the map reads it in sub_1431E10).
//  - FastTravelEntry (vt 0x02719DA8, 0x20 B): +0x8 EntryName (wchar_t*), +0xC TargetWorld, +0x10 ReferenceEntity,
//    +0x14 Portal, +0x18 Profile (handles), +0x1C Locked (byte). A handle: +0 object, +8 bit 31 loaded, +0xC / +0x10
//    the 64-bit ObjectID (HandleContainer insert sub_A0BBF0; the null handle is 0x04DD5F8C).
//  - The world map's confirm: the Flash callback "loadFastTravel" (0x026CC058, registered by sub_14DF800) is sub_14BAF40:
//    it parses the icon's entity id (decimal u64, sub_98FC60), finds the entry whose ReferenceEntity has that id
//    (sub_1A98A10 -> sub_1A91E60), refuses a locked one (+0x1C), and calls FastTravelEntry::Travel sub_1A91BC0.
//    The scripted ActionFastTravel (vt 0x026AF448, slot 22 sub_12CF540) reaches the same Travel through sub_1A989C0
//    (by name) and sub_1AAAD80 (by reference).
//  - FastTravelEntry::Travel sub_1A91BC0 (thiscall entry, one stack argument it never reads; retn 4): TargetWorld and
//    Portal go to *(0x04E38128)+0x11D8 / +0x11DC, the game state *(0x02ABEAE4) gets request (2, 14) (sub_447E70); if the
//    target world is the current one (sub_550D80): a portal teleport (sub_4965E0 -> sub_718F70) and sub_6F2FE0; else the
//    request (0x100, 15): the world change.
//  - "Fast travel available now" is the map's sub_1431E10 (each fast-travel icon's state 1 = available, 6 = not;
//    sub_14DD550). Allowed() below is that function without its map-page byte (page+4 -> +0x70), see Allowed.
// AC4BFMP.exe: no "FastTravel" in it (find_bytes, ASCII and UTF-16 "FastTravel", UTF-16 "loadFastTravel": 0 hits over the
// whole image; control: the same patterns hit 12 / 1 times in AC4BFSP.exe). Multiplayer has no fast travel to copy.
#include <cstdint>

namespace v2::engine::travel {

struct Entry {
    void*    ptr = nullptr;      // the FastTravelEntry
    uint32_t vt = 0;             // its vtable (0x02719DA8 expected)
    uint64_t refId = 0;          // its ReferenceEntity's ObjectID: the map icon's entity, what the world map's confirm names
    uint64_t worldId = 0;        // its TargetWorld's ObjectID
    void*    refEnt = nullptr;   // the ReferenceEntity when loaded here and its own handle cell (+0xC8) is that handle
    uint8_t  locked = 0;
    char     name[48] = {};      // EntryName, ASCII (other code units '?')
};

// One FastTravelEntry::Travel call seen by the detour (the map's confirm, a mission's ActionFastTravel, GoAnnounced).
struct Seen {
    Entry    e;
    uint32_t caller = 0;         // its return address: 0x014BAFF3 the map, 0x01A989F4 / 0x01AAADBD ActionFastTravel
    uint32_t thread = 0;         // the calling thread
    bool     sent = false;       // the observer sent it at once
};
// Any thread, from the detour, before the travel runs. Returns true when it sent the travel to the peers itself.
using Observer = bool (*)(const Seen&);

bool Install(Observer obs);                       // init: FunctionHook on FastTravelEntry::Travel 0x01A91BC0
bool Take(Seen* out);                             // game tick: the travels seen since, oldest first
// Raw reads only (the manager walk replicates sub_1A91E60's filters: the entry loaded, a name, a TargetWorld and a
// Portal). False: no manager / no such entry.
bool Describe(void* entry, Entry* out);
bool FindByRef(uint64_t refId, Entry* out);
int  FindByWorld(uint64_t worldId, Entry* out);   // the first entry whose TargetWorld is that world; returns the matches
bool FindByName(const char* name, Entry* out);
int  Count();                                     // entries in the manager (0: none / no manager)
bool At(int i, Entry* out);
// The map's "fast travel available now" (sub_1431E10) here: 0 = available, else the first veto (ReasonName). Game tick.
int  Allowed();
const char* ReasonName(int r);
// Game tick. Go: FastTravelEntry::Travel through the detour's trampoline (our own follow: not seen, not announced).
// GoAnnounced (DevTools): through the hooked entry point, seen and announced as if the map had confirmed it.
bool Go(void* entry);
bool GoAnnounced(void* entry);
uint32_t SeenCount();

}  // namespace v2::engine::travel
