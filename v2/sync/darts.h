#pragma once
// sync/darts ([Coop] DartObserve, default 0): a measurement for the blowpipe dart relay (docs/v2/design/customization-relay.md).
// Every berserk / sleep reaction applied here (engine/darts, observe-only hooks) is logged with the body's guard NetId
// (sync/owned: ours / replica / unsynced) and whether its source is our player; one our player caused on a synced guard is
// sent to every peer (wire::kDartHit), and the receiver logs whether that guard is a body there and who owns it. Nothing
// is applied anywhere. Game tick only.
namespace v2::darts {
void Init();
}
