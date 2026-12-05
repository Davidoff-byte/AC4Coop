#pragma once
namespace v2::avatar {
void Init();   // init thread, after net::Start: the avatar record handlers and the capture tick
// Game tick: the local player's position as of this tick's capture, and a peer's newest received position.
bool LocalPos(float out[3]);
bool PeerPos(unsigned char peer, float out[3]);
// Game tick: the local player's context in this tick's capture (AIActor::GetCurrentContextID; 4 = on the ground), -1 none.
int  LocalContext();
// Game tick (sync/travel): our world's ObjectID in this tick's capture (0 = none), and a peer's world in its newest pose
// (false: no pose from it, or silent for 20 s).
unsigned long long LocalWorld();
bool PeerWorld(unsigned char peer, unsigned long long* worldId);
// Game tick: a peer's body here as last sampled (only while it has one in our world): position, facing (matrix row 1 x, y),
// the peer's context, and whether it stands on its ghost's deck (sync/peership DeckPlan).
bool PeerStand(unsigned char peer, float pos[3], float facing[2], int* ctx, bool* aboard);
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
// Phase 3E (sync/owned AssassinPair): one hook called at the end of every puppet's own update, after the drive, with the
// peer id, the puppet's entity and Human (the puppet's own thread: it may write that puppet and call the engine on it).
using PuppetHook = void (*)(unsigned char peer, void* ent, void* human);
void  SetPuppetHook(PuppetHook fn);   // init only
}
