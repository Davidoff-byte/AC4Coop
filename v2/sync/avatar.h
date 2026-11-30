#pragma once
namespace v2::avatar {
void Init();   // init thread, after net::Start: the avatar record handlers and the capture tick
// Game tick: the local player's position as of this tick's capture, and a peer's newest received position.
bool LocalPos(float out[3]);
bool PeerPos(unsigned char peer, float out[3]);
// Any thread: the entity of a peer's puppet on this machine (null when none). Published on spawn / removal.
void* PuppetEntity(unsigned char peer);
void* PuppetHuman(unsigned char peer);
// Any thread: planUs of the last plan whose ghost the puppet's own update wrote (sync/peership, [Coop] PeerShipDeck).
unsigned long long DeckAppliedUs(unsigned char peer);
unsigned DeckSeq(unsigned char peer);   // odd while that update writes the ghost and the body
// Phase 3c fight mode (sync/combat): while on, the action copy pauses so the puppet's own fight state machine animates it
// (engine/puppet DriveState::fight). PuppetBhv: 1 = fight mode on and settled (the action copy paused; the behaviour stays
// off since 2026-11-29), 0 = off, -1 = not yet / no puppet.
void  SetPuppetFight(unsigned char peer, bool on);
int   PuppetBhv(unsigned char peer);
}
