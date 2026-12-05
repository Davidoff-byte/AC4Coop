#pragma once
// sync/travel ([Coop] TravelFollow, TravelKey; docs/v2/design/travel-together.md): travel together.
// - Ours: every FastTravelEntry::Travel this copy makes (the world map's confirm, a mission's ActionFastTravel) is told to
//   every peer (kTravel: the entry's ReferenceEntity id, its TargetWorld id, its name), from the detour itself when that
//   runs on the tick thread, else from the next tick.
// - Theirs: TravelFollow=2 follows at once: the same entry (found here by its ReferenceEntity id) through the same
//   FastTravelEntry::Travel, once the map's own "fast travel available now" (engine/travel Allowed) says yes (retried
//   for 60 s). TravelKey (a virtual-key code) does the same on a press: the partner's last destination, else an entry
//   whose TargetWorld is the partner's current world. With TravelFollow >= 1, RegroupKey does it too while the partner is
//   in another world (sync/regroup).
// - The partner in another world (its pose's world id is not ours): a "[Travel] notice" line, and with PartnerMarker the
//   follow map icon on its last destination's map entity when that entity is loaded here.
// Our own follow goes through the detour's trampoline: it is not told back (no echo). Game tick only.
namespace v2::travel {
void Init();
// Game tick: the partner (the first live peer) is in another world than ours, as its newest pose says; false when the
// module is off or nothing is known.
bool PartnerElsewhere();
// Game tick: go to the partner's world / last destination now (why: a log tag). False = refused (logged).
bool GoToPartner(const char* why);
#ifdef AC4COOP_DEVTOOLS
// DevTools pilot (S-travel): op 1 = travel to the entry named `name` through the hooked Travel (announced like the map's
// confirm), 2 = set this copy's follow mode to `arg` (0-2), 3 = the travel key's action, 4 = log every entry, 5 = as 1 for
// the entry whose ReferenceEntity id is `refId`. Game tick.
int DevCommand(int op, int arg, const char* name, unsigned long long refId);
#endif
}
