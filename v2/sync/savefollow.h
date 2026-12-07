#pragma once
// sync/savefollow: [Coop] SaveFollow (the owner 2026-12-07: "the guest's save should always follow the host's save").
// The host's game save (the plain bytes of every read and successful write of a key >= 0, engine/savegame) goes to every
// peer over net/blob, from the title menu on. A guest that has the host's bytes:
//   - loads them: its read of the host's slot (the key the host read or wrote) returns the host's bytes instead of its own
//     (waits up to 10 s for a transfer in progress). The game reads every slot once, ~3 s after start (SV1), so the first
//     read waits up to [Coop] SaveFollowWaitSec for the host's save: the guest joins at the title (F8) within that time;
//   - saves them: its write of the host's slot writes the host's newest bytes instead of its own, so its disk save follows.
// Other slots are untouched (SV1: substituting every slot showed the host's save in 8 empty slots).
// Before the first substitution per key the guest's own bytes are kept in <ASI dir>\AC4Coop_save_backup\ (plain, as the
// game hands them over: not the on-disk XOR form). Key -1 is never touched. Without the host's bytes nothing changes.
namespace v2::savefollow {

void Init();

}  // namespace v2::savefollow
