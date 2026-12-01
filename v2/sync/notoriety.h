#pragma once
// sync/notoriety ([Coop] SharedNotoriety, default 0): one wanted level per kind (land, naval) shared by the players.
// Design and RE map: docs/v2/design/shared-notoriety.md.
// - Each copy watches its own engine level and points per kind (engine/notoriety). A change it did not apply itself,
//   made while the engine's own validator accepts changes of that kind (sub_1271A30), is a local change: the copy bumps
//   the kind's version and sends it (wire::kNotoriety, every peer, on change and at 2 Hz).
// - A newer version from a peer (version, then the higher level, then the higher points) is applied through the
//   engine's own routes (engine/notoriety Apply): so a crime on either copy raises both, a poster / bribe on either copy
//   lowers both, and two changes inside one round trip settle on the more wanted one.
// - While the validator refuses that kind (a mission lock or forced-notoriety scope, the system off, naval: not at the
//   ship) the copy neither sends its changes nor applies; when it accepts again the copy takes the shared value. A new
//   NotorietyLogic (a reload) counts the same way.
// Game tick only.
namespace v2::notoriety {
void Init();
}
